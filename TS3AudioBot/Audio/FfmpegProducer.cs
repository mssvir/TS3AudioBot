// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017  TS3AudioBot contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the Open Software License v. 3.0
//
// You should have received a copy of the Open Software License along with this
// program. If not, see <https://opensource.org/licenses/OSL-3.0>.

using System;
using System.ComponentModel;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot.Config;
using TS3AudioBot.Helper;
using TSLib.Audio;
using TSLib.Helper;
using TSLib.Scheduler;

namespace TS3AudioBot.Audio
{
	public class FfmpegProducer : IPlayerSource, ISampleInfo, IDisposable
	{
		private static readonly NLog.Logger Log = NLog.LogManager.GetCurrentClassLogger();
		private readonly Id id;
		private static readonly Regex FindDurationMatch = new Regex(@"^\s*Duration: (\d+):(\d\d):(\d\d).(\d\d)", Util.DefaultRegexConfig);
		private static readonly Regex IcyMetadataMacher = new Regex("((\\w+)='(.*?)';\\s*)+", Util.DefaultRegexConfig);
		private static readonly TimeSpan retryOnDropBeforeEnd = TimeSpan.FromSeconds(10);
		private static readonly FfmpegStartAdmissionGate FfmpegStartGate = new FfmpegStartAdmissionGate();

		private readonly ConfToolsFfmpeg config;
		private readonly Func<IFfmpegProcess> createProcess;
		
		// Static property to hold HLS options from configuration
		public static Config.ConfigValue<string>? HlsOptions { private get; set; }
		
		// Static property to hold cookie file path for YouTube HLS access
		public static Config.ConfigValue<string>? CookieFile { private get; set; }

		public event EventHandler? OnSongEnd;
		public event EventHandler<SongInfoChanged>? OnSongUpdated;

		private readonly DedicatedTaskScheduler scheduler;
		// One short atomic ownership transition per start, seek, retry or stop.
		// No locks around pipe reads, HTTP, process start/stop or callbacks.
		private readonly PlaybackSourceSlot<FfmpegInstance> source = new PlaybackSourceSlot<FfmpegInstance>();
		private FfmpegInstance? ffmpegInstance => source.Current.Value;

		// A pending HTTP request has exactly two owners: the operation and the
		// registration slot. Transfer the slot reference before cancelling so
		// completion cannot dispose its CTS concurrently with Cancel().
		private sealed class IcyRequest
		{
			internal readonly PlaybackSourceSlot<FfmpegInstance>.State Pending;
			internal readonly CancellationTokenSource Cancellation = new CancellationTokenSource();
			private int references = 2;
			internal IcyRequest(PlaybackSourceSlot<FfmpegInstance>.State pending) => Pending = pending;
			internal void Release()
			{
				if (Interlocked.Decrement(ref references) == 0) Cancellation.Dispose();
			}
			internal void CancelAndRelease()
			{
				try { Cancellation.Cancel(); }
				catch (AggregateException ex) { Log.Debug(ex, "ICY request cancellation callback failed"); }
				finally { Release(); }
			}
		}

		private readonly object icyRequestGate = new object();
		private IcyRequest? icyRequest;

		private IcyRequest? RegisterIcyRequest(PlaybackSourceSlot<FfmpegInstance>.State pending)
		{
			IcyRequest? previous;
			IcyRequest current;
			lock (icyRequestGate)
			{
				if (!source.IsCurrent(pending)) return null;
				previous = icyRequest;
				current = new IcyRequest(pending);
				icyRequest = current;
			}
			previous?.CancelAndRelease();
			return current;
		}

		private void CancelSupersededIcyRequest()
		{
			IcyRequest? previous;
			lock (icyRequestGate)
			{
				previous = icyRequest;
				if (previous == null || source.IsCurrent(previous.Pending)) return;
				icyRequest = null;
			}
			previous.CancelAndRelease();
		}

		private void CompleteIcyRequest(IcyRequest request)
		{
			lock (icyRequestGate)
			{
				if (ReferenceEquals(icyRequest, request))
				{
					icyRequest = null;
					request.Release();
				}
			}
			request.Release();
		}

		private sealed class EndEvent : EventArgs
		{
			internal readonly object Generation;
			internal EndEvent(object generation) { Generation = generation; }
		}

		internal bool IsCurrentEvent(EventArgs args)
		{
			var state = source.Current;
			if (args is EndEvent end) return ReferenceEquals(state.Generation, end.Generation) && state.Value == null;
			if (args is SongInfoChanged info)
				return state.Value != null && ReferenceEquals(state.Generation, info.SourceGeneration);
			return false;
		}

		private void NotifyEnd(object generation)
		{
			var args = new EndEvent(generation);
			if (IsCurrentEvent(args)) OnSongEnd?.Invoke(this, args);
		}

		private PlaybackSourceSlot<FfmpegInstance>.State? BeginReplacement(
			PlaybackSourceSlot<FfmpegInstance>.State? expected = null)
		{
			var next = source.Begin(expected, out var retired);
			if (next != null) CancelSupersededIcyRequest();
			CloseRetired(retired);
			return next;
		}

		private static void CloseRetired(FfmpegInstance? instance)
		{
			if (instance == null) return;
			instance.OnMetaUpdated = null;
			instance.Close();
		}


		public int SampleRate { get; } = 48000;
		public int Channels { get; } = 2;
		public int BitsPerSample { get; } = 16;

		public FfmpegProducer(ConfToolsFfmpeg config, DedicatedTaskScheduler scheduler, Id id)
			: this(config, scheduler, id, FfmpegProcessFactory.CreateConfigured) { }

		internal FfmpegProducer(ConfToolsFfmpeg config, DedicatedTaskScheduler scheduler, Id id, Func<IFfmpegProcess> createProcess)
		{
			this.config = config;
			this.scheduler = scheduler;
			this.id = id;
			this.createProcess = createProcess ?? throw new ArgumentNullException(nameof(createProcess));
		}

		public Task AudioStart(string url, TimeSpan? startOff = null)
		{
			StartFfmpegProcess(url, startOff ?? TimeSpan.Zero);
			return Task.CompletedTask;
		}

		public async Task AudioStartIcy(string url) => await StartFfmpegProcessIcy(url);

		// Application boundary consumes the real start result; legacy public
		// wrappers retain their signatures and behavior for existing callers.
		internal Task<R<FfmpegInstance, string>> StartForPlayer(string url, TimeSpan? offset, bool icy)
			=> icy ? StartFfmpegProcessIcy(url) : Task.FromResult(StartFfmpegProcess(url, offset));

		public void AudioStop()
		{
			StopFfmpegProcess();
		}

		public TimeSpan? Length => GetCurrentSongLength();

		public TimeSpan? Position => ffmpegInstance?.AudioTimer.SongPosition;

		public Task Seek(TimeSpan position)
		{
			var result = SetPosition(position);
			// Start errors may contain local paths or process details. Keep
			// those in diagnostic logs, not in a public command response.
			if (!result.Ok) throw Error.LocalStr("Unable to seek audio source.");
			return Task.CompletedTask;
		}

		public int Read(byte[] buffer, int offset, int length, out Meta? meta)
		{
			meta = default;
			int read;

			var snapshot = source.Current;
			var instance = snapshot.Value;

			if (instance is null)
				return 0;

			try
			{
				read = instance.FfmpegProcess.Output.Read(buffer, offset, length);
			}
			catch (Exception ex)
			{
				read = 0;
				Log.Debug(ex, "Can't read ffmpeg");
			}

			// A read may complete after a different start/stop/seek retired it.
			if (!source.IsCurrent(snapshot)) return 0;
			if (read == 0)
			{
				AssertNotMainScheduler();
				HandleEmpty(snapshot, instance);
				return 0;
			}

			instance.HasTriedToReconnect = false;
			instance.AudioTimer.PushBytes(read);

			// Track position for HLS playback to detect unexpected jumps
			if (instance.IsHlsPlayback)
			{
				var currentPosition = instance.AudioTimer.SongPosition;
				
				// Check for backward position jumps (chunk ordering issues)
				// Allow small variations due to timing precision, but flag significant jumps
				if (currentPosition < instance.LastReportedPosition - TimeSpan.FromMilliseconds(500))
				{
					Log.Warn("HLS playback position jumped backward! Previous: {0}, Current: {1}, Jump: {2}ms",
						instance.LastReportedPosition,
						currentPosition,
						(instance.LastReportedPosition - currentPosition).TotalMilliseconds);
					instance.HasDetectedPositionJump = true;
				}
				
				// Update last reported position periodically (every ~1 second of playback)
				if (currentPosition - instance.LastReportedPosition > TimeSpan.FromSeconds(1))
				{
					instance.LastReportedPosition = currentPosition;
				}
			}

			return source.IsCurrent(snapshot) ? read : 0;
		}

		private void HandleEmpty(PlaybackSourceSlot<FfmpegInstance>.State snapshot, FfmpegInstance instance)
		{
			if (!source.IsCurrent(snapshot) || !instance.FfmpegProcess.HasExited) return;

			var position = instance.AudioTimer.SongPosition;
			var duration = instance.ParsedSongLength;
			bool retry = !instance.HasTriedToReconnect && (instance.IsIcyStream ||
				(!instance.IsHlsPlayback && duration.HasValue && position + retryOnDropBeforeEnd < duration.Value));
			if (retry)
			{
				// Only the captured instance may initiate recovery. An explicit
				// replacement or stop wins, including during the ICY HTTP await.
				var pending = BeginReplacement(snapshot);
				if (pending == null) return;
				R<FfmpegInstance, string> result;
				try
				{
					result = instance.IsIcyStream
						? StartFfmpegProcessIcy(instance.ReconnectUrl, pending, true).GetAwaiter().GetResult()
						: StartUrl(instance.ReconnectUrl, position, pending, true);
				}
				catch (Exception ex)
				{
					Log.Debug(ex, "FFmpeg recovery failed");
					NotifyEnd(pending.Generation);
					return;
				}
				if (!result.Ok) NotifyEnd(pending.Generation);
				return;
			}

			if (!source.Retire(snapshot)) return;
			if (instance.IsHlsPlayback && instance.HasDetectedPositionJump)
				Log.Warn("HLS playback ended with detected position jumps. Chunks may have played out of order.");
			CloseRetired(instance);
			NotifyEnd(snapshot.Generation);
		}

		private R<FfmpegInstance, string> SetPosition(TimeSpan value)
		{
			if (value < TimeSpan.Zero)
				throw new ArgumentOutOfRangeException(nameof(value));
			var snapshot = source.Current;
			var instance = snapshot.Value;
			if (instance is null)
				return "No instance running";
			if (instance.IsIcyStream)
				return "Cannot seek icy stream";
			var lastLink = instance.ReconnectUrl;
			if (lastLink is null)
				return "No current url active";
			var pending = BeginReplacement(snapshot);
			if (pending == null) return "Playback superseded";
			R<FfmpegInstance, string> result;
			try { result = StartUrl(lastLink, value, pending, false); }
			catch (Exception ex)
			{
				Log.Debug(ex, "FFmpeg seek failed");
				result = "Unable to seek audio source";
			}
			// The old process was already retired. A failed replacement
			// must follow the existing playback-loss path rather than leave
			// the player attached to an empty producer indefinitely. An
			// explicit stop or newer replacement invalidates this event.
			if (!result.Ok) NotifyEnd(pending.Generation);
			return result;
		}

		private R<FfmpegInstance, string> StartFfmpegProcess(string url, TimeSpan? offsetOpt)
		{
			var pending = BeginReplacement()!;
			return StartUrl(url, offsetOpt, pending, false);
		}

		private R<FfmpegInstance, string> StartUrl(string url, TimeSpan? offsetOpt,
			PlaybackSourceSlot<FfmpegInstance>.State pending, bool recovery)
		{
			if (!source.IsCurrent(pending)) return "Playback superseded";
			Log.Trace("Start FFmpeg request");
			var offset = offsetOpt ?? TimeSpan.Zero;
			bool isHls = IsHlsUrl(url);
			var arguments = isHls ? BuildHlsArguments(url, offset) : FfmpegArguments.ForUrl(url, offset);
			if (isHls)
				Log.Info("HLS URL detected, using sequential processing flags");

			var newInstance = new FfmpegInstance(
				createProcess(),
				url,
				new PreciseAudioTimer(this)
				{
					SongPositionOffset = offset,
				})
			{
				IsHlsPlayback = isHls,
				HasTriedToReconnect = recovery
			};

			return StartFfmpegProcessInternal(newInstance, arguments, pending);
		}

		private Task<R<FfmpegInstance, string>> StartFfmpegProcessIcy(string url)
			=> StartFfmpegProcessIcy(url, BeginReplacement()!, false);

		private async Task<R<FfmpegInstance, string>> StartFfmpegProcessIcy(string url,
			PlaybackSourceSlot<FfmpegInstance>.State pending, bool recovery)
		{
			var request = RegisterIcyRequest(pending);
			if (request == null) return "Playback superseded";
			var cancellation = request.Cancellation.Token;
			Log.Trace("Start icy-stream request");

			try
			{
				var response = await WebWrapper
					.Request(url)
					.WithHeader("Icy-MetaData", "1")
					.UnsafeResponse(cancellation);

				if (!int.TryParse(response.Headers.GetSingle("icy-metaint"), out var metaint) || metaint <= 0)
				{
					response.Dispose();
					return "Invalid icy stream tags";
				}

				try
				{
					var stream = await response.Content.ReadAsStreamAsync(cancellation);
					return StartIcyStream(url, stream, metaint, response, pending, recovery);
				}
				catch
				{
					response.Dispose();
					throw;
				}
			}
			catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
			{
				return "Playback superseded";
			}
			catch (Exception ex)
			{
				var error = $"Unable to create icy-stream ({ex.Message})";
				Log.Warn(ex, error);
				return error;
			}
			finally { CompleteIcyRequest(request); }
		}

		// Own the supplied stream (and optional HTTP response) on every path.
		// The reader must not consume input before the child has started.
		internal R<FfmpegInstance, string> StartIcyStream(string url, Stream stream, int metaint, IDisposable? owner = null)
			=> StartIcyStream(url, stream, metaint, owner, metaint > 0 ? BeginReplacement() : null, false);

		private R<FfmpegInstance, string> StartIcyStream(string url, Stream stream, int metaint, IDisposable? owner,
			PlaybackSourceSlot<FfmpegInstance>.State? pending, bool recovery)
		{
			if (metaint <= 0)
			{
				try { stream.Dispose(); } finally { owner?.Dispose(); }
				return "Invalid icy stream tags";
			}

			if (pending == null || !source.IsCurrent(pending))
			{
				try { stream.Dispose(); } finally { owner?.Dispose(); }
				return "Playback superseded";
			}

			FfmpegInstance instance;
			try
			{
				instance = new FfmpegInstance(createProcess(), url, new PreciseAudioTimer(this), stream, metaint, owner)
				{
					HasTriedToReconnect = recovery
				};
				instance.OnMetaUpdated = e =>
				{
					e.SourceGeneration = pending.Generation;
					if (ReferenceEquals(source.Current.Value, instance) && IsCurrentEvent(e))
						OnSongUpdated?.Invoke(this, e);
				};
			}
			catch
			{
				try { stream.Dispose(); } finally { owner?.Dispose(); }
				throw;
			}
			return StartFfmpegProcessInternal(instance, FfmpegArguments.ForIcy(), pending);
		}

		private R<FfmpegInstance, string> StartFfmpegProcessInternal(FfmpegInstance instance, IReadOnlyList<string> arguments,
			PlaybackSourceSlot<FfmpegInstance>.State pending)
		{
			if (!source.IsCurrent(pending))
			{
				CloseRetired(instance);
				return "Playback superseded";
			}
			if (!FfmpegStartGate.TryEnter(out var retryAfter))
			{
				var error = $"FFmpeg start temporarily throttled after operating system resource exhaustion. Retry after approximately {Math.Ceiling(retryAfter.TotalMilliseconds):0} ms.";
				Log.Warn(error);
				instance.Close();
				return error;
			}

			try
			{
				Log.Debug("Starting ffmpeg with {0} arguments", arguments.Count);
				instance.FfmpegProcess.Start(config.Path.Value, arguments, instance.HandleErrorLine);
				FfmpegStartGate.RecordSuccess();
				instance.FfmpegProcess.BeginErrorRead();

				instance.AudioTimer.Start();

				if (!source.Publish(pending, instance))
				{
					CloseRetired(instance);
					return "Playback superseded";
				}

				if (instance.IsIcyStream)
				{
					new Thread(() => instance.ReadStreamLoop(id))
					{
						Name = $"IcyStreamReader[{id}]",
						IsBackground = true,
					}.Start();
				}

				return instance;
			}
			catch (Exception ex)
			{
				string error;
				if (IsFfmpegStartResourceExhaustion(ex))
				{
					var cooldown = FfmpegStartGate.RecordResourceFailure();
					error = $"{DescribeFfmpegStartError(ex)} New FFmpeg starts are throttled for approximately {Math.Ceiling(cooldown.TotalMilliseconds):0} ms.";
				}
				else
				{
					FfmpegStartGate.RecordNonResourceFailure();
					error = DescribeFfmpegStartError(ex);
				}

				Log.Error(ex, error);
				// Never retire a newer instance on failure of this start.
				var current = source.Current;
				if (ReferenceEquals(current.Value, instance)) source.Retire(current);
				CloseRetired(instance);
				return error;
			}
		}

		private static bool IsFfmpegStartResourceExhaustion(Exception ex)
			=> RuntimeInformation.IsOSPlatform(OSPlatform.Linux)
				&& ex is Win32Exception win32
				&& win32.NativeErrorCode == 11;

		private static string DescribeFfmpegStartError(Exception ex)
		{
			if (!(ex is Win32Exception win32))
				return $"Unable to create stream ({ex.Message})";

			if (win32.NativeErrorCode == 2)
				return $"Ffmpeg could not be found ({win32.Message})";

			if (IsFfmpegStartResourceExhaustion(ex))
				return $"Unable to start ffmpeg: operating system process/thread resources are temporarily exhausted (EAGAIN/errno 11: {win32.Message})";

			return $"Unable to start ffmpeg (native error {win32.NativeErrorCode}: {win32.Message})";
		}

		private void StopFfmpegProcess()
		{
			_ = BeginReplacement();
		}

		private TimeSpan? GetCurrentSongLength() => ffmpegInstance?.ParsedSongLength;

		private void AssertNotMainScheduler()
		{
			if (TaskScheduler.Current == scheduler)
				throw new Exception("Cannot read on own scheduler. Throwing to prevent deadlock");
		}

		private static bool IsHlsUrl(string url)
		{
			if (string.IsNullOrEmpty(url))
			{
				Log.Trace("IsHlsUrl: URL is null or empty");
				return false;
			}

			bool isHls = url.Contains("manifest.googlevideo.com")
				|| url.Contains(".m3u8")
				|| url.Contains("hls_playlist");

			Log.Debug("HLS input detected: {0}", isHls);

			return isHls;
		}

		private static IReadOnlyList<string> BuildHlsArguments(string url, TimeSpan offset)
		{
			var cookieFilePath = CookieFile?.Value;
			if (!string.IsNullOrEmpty(cookieFilePath) && !File.Exists(cookieFilePath))
			{
				Log.Warn("Configured HLS cookie file is unavailable");
				cookieFilePath = null;
			}
			if (!FfmpegArguments.TryParseHlsOptions(HlsOptions?.Value, out var custom))
				Log.Warn("Invalid HLS options; using defaults");
			return FfmpegArguments.ForHls(url, offset, cookieFilePath, custom);
		}

		public void Dispose()
		{
			StopFfmpegProcess();
		}

		internal sealed class FfmpegInstance
		{
			public IFfmpegProcess FfmpegProcess { get; }
			public bool HasTriedToReconnect { get; set; }
			public string ReconnectUrl { get; }
			public bool IsIcyStream => IcyStream != null;

			public PreciseAudioTimer AudioTimer { get; }
			public TimeSpan? ParsedSongLength { get; set; } = null;

			public Stream? IcyStream { get; }
			public int IcyMetaInt { get; }
			private int closed;
			public bool Closed => Volatile.Read(ref closed) != 0;
			private readonly IDisposable? icyOwner;
			private int icyInputReleased;

			public Action<SongInfoChanged>? OnMetaUpdated;

			public TimeSpan LastReportedPosition { get; set; } = TimeSpan.Zero;
			public bool IsHlsPlayback { get; set; }
			public bool HasDetectedPositionJump { get; set; }

			public FfmpegInstance(IFfmpegProcess process, string url, PreciseAudioTimer timer) : this(process, url, timer, null!, 0) { }
			public FfmpegInstance(IFfmpegProcess process, string url, PreciseAudioTimer timer, Stream icyStream, int icyMetaInt, IDisposable? icyOwner = null)
			{
				FfmpegProcess = process;
				ReconnectUrl = url;
				AudioTimer = timer;
				IcyStream = icyStream;
				IcyMetaInt = icyMetaInt;
				this.icyOwner = icyOwner;

				HasTriedToReconnect = false;
			}

			public void Close()
			{
				if (Interlocked.Exchange(ref closed, 1) != 0)
					return;

				try { FfmpegProcess.Dispose(); } catch { }
				ReleaseIcyInput();
			}

			private void ReleaseIcyInput()
			{
				if (Interlocked.Exchange(ref icyInputReleased, 1) != 0) return;
				try { IcyStream?.Dispose(); } catch { }
				try { icyOwner?.Dispose(); } catch { }
			}

			public void HandleErrorLine(string line)
			{

				if (ParsedSongLength is null)
				{
					var match = FindDurationMatch.Match(line);
					if (!match.Success)
						return;

					int hours = int.Parse(match.Groups[1].Value, CultureInfo.InvariantCulture);
					int minutes = int.Parse(match.Groups[2].Value, CultureInfo.InvariantCulture);
					int seconds = int.Parse(match.Groups[3].Value, CultureInfo.InvariantCulture);
					int millisec = int.Parse(match.Groups[4].Value, CultureInfo.InvariantCulture) * 10;
					ParsedSongLength = new TimeSpan(0, hours, minutes, seconds, millisec);
				}

				//if (!HasIcyTag && line.AsSpan().TrimStart().StartsWith("icy-".AsSpan()))
				//{
				//	HasIcyTag = true;
				//}
			}

			public void ReadStreamLoop(Id id)
			{
				if (IcyStream is null)
					throw new InvalidOperationException("Instance is not an icy stream");

				Tools.SetLogId(id.ToString());
				const int IcyMaxMeta = 255 * 16;
				const int ReadBufferSize = 4096;

				var buffer = new byte[Math.Max(ReadBufferSize, IcyMaxMeta)];
				bool cleanEof = false;

				// An I/O exception can consume an unknown prefix of either an
				// audio or metadata frame. Never resume at a guessed boundary.
				// Retire this child/stream; the existing generation-aware
				// playback recovery path owns any replacement.
				try
				{
					while (!Closed)
					{
						int audioRemaining = IcyMetaInt;
						while (audioRemaining > 0 && !Closed)
						{
							int read = IcyStream.Read(buffer, 0, Math.Min(ReadBufferSize, audioRemaining));
							if (Closed) return;
							if (read == 0)
							{
								// Only EOF at a complete ICY frame boundary is clean.
								cleanEof = audioRemaining == IcyMetaInt;
								return;
							}
							FfmpegProcess.Input.Write(buffer, 0, read);
							audioRemaining -= read;
						}
						if (Closed) return;

						int metaByte = IcyStream.ReadByte();
						if (metaByte < 0 || Closed) return;
						if (metaByte == 0) continue;

						int metaLength = metaByte * 16;
						int metaRead = 0;
						while (metaRead < metaLength && !Closed)
						{
							int read = IcyStream.Read(buffer, metaRead, metaLength - metaRead);
							if (read == 0 || Closed) return;
							metaRead += read;
						}
						if (Closed) return;

						var metaString = Tools.Utf8Encoder.GetString(buffer, 0, metaLength).TrimEnd('\0');
						Log.Debug("Meta: {0}", metaString);
						// A subscriber failure cannot affect the wire framing:
						// all metadata bytes have already been consumed.
						try { OnMetaUpdated?.Invoke(ParseIcyMeta(metaString)); }
						catch (Exception ex) { Log.Warn(ex, "ICY metadata callback failed"); }
					}
				}
				catch (Exception ex)
				{
					if (!Closed) Log.Warn(ex, "ICY frame read/write failed; retiring stream");
				}
				finally
				{
					if (cleanEof && !Closed)
					{
						// Send EOF to the decoder, but keep stdout alive until
						// playback drains it. Only the owner retires the child.
						try { FfmpegProcess.Input.Dispose(); ReleaseIcyInput(); }
						catch (Exception ex) { Log.Warn(ex, "ICY decoder input close failed"); Close(); }
					}
					else Close();
				}
			}

			private static SongInfoChanged ParseIcyMeta(string metaString)
			{
				var songInfo = new SongInfoChanged();
				var match = IcyMetadataMacher.Match(metaString);
				if (match.Success)
				{
					for (int i = 0; i < match.Groups[1].Captures.Count; i++)
					{
						switch (match.Groups[2].Captures[i].Value.ToUpperInvariant())
						{
						case "STREAMTITLE":
							songInfo.Title = match.Groups[3].Captures[i].Value;
							break;
						}
					}
				}
				return songInfo;
			}
		}
	}
}
