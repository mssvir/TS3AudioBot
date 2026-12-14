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

		public event EventHandler? OnSongEnd;
		public event EventHandler<SongInfoChanged>? OnSongUpdated;

		private readonly DedicatedTaskScheduler scheduler;
		private FfmpegInstance? ffmpegInstance;

		public int SampleRate { get; } = 48000;
		public int Channels { get; } = 2;
		public int BitsPerSample { get; } = 16;

		public FfmpegProducer(ConfToolsFfmpeg config, DedicatedTaskScheduler scheduler, Id id)
			: this(config, scheduler, id, () => FfmpegProcessFactory.Create(FfmpegProcessMode.Managed)) { }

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

		public void AudioStop()
		{
			StopFfmpegProcess();
		}

		public TimeSpan? Length => GetCurrentSongLength();

		public TimeSpan? Position => ffmpegInstance?.AudioTimer.SongPosition;

		public Task Seek(TimeSpan position) { SetPosition(position); return Task.CompletedTask; }

		public int Read(byte[] buffer, int offset, int length, out Meta? meta)
		{
			meta = default;
			int read;

			var instance = ffmpegInstance;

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

			if (read == 0)
			{
				AssertNotMainScheduler();

				var (ret, triggerEndSafe) = instance.IsIcyStream
					? OnReadEmptyIcy(instance)
					: OnReadEmpty(instance);
				if (ret)
					return 0;

				if (instance.FfmpegProcess.HasExited)
				{
					Log.Trace("Ffmpeg has exited");
					AudioStop();
					triggerEndSafe = true;
				}

				if (triggerEndSafe)
				{
					OnSongEnd?.Invoke(this, EventArgs.Empty);
					return 0;
				}
			}

			instance.HasTriedToReconnect = false;
			instance.AudioTimer.PushBytes(read);
			return read;
		}

		private (bool ret, bool trigger) OnReadEmpty(FfmpegInstance instance)
		{
			if (instance.FfmpegProcess.HasExited && !instance.HasTriedToReconnect)
			{
				var expectedStopLength = GetCurrentSongLength();
				Log.Trace("Expected song length {0}", expectedStopLength);
				if (expectedStopLength != TimeSpan.Zero)
				{
					var actualStopPosition = instance.AudioTimer.SongPosition;
					Log.Trace("Actual song position {0}", actualStopPosition);
					if (actualStopPosition + retryOnDropBeforeEnd < expectedStopLength)
					{
						Log.Debug("Connection to song lost, retrying at {0}", actualStopPosition);
						instance.HasTriedToReconnect = true;
						var newInstance = SetPosition(actualStopPosition);
						if (newInstance.Ok)
						{
							newInstance.Value.HasTriedToReconnect = true;
							return (true, false);
						}
						else
						{
							Log.Debug("Retry failed {0}", newInstance.Error);
							return (false, true);
						}
					}
				}
			}
			return (false, false);
		}

		private (bool ret, bool trigger) OnReadEmptyIcy(FfmpegInstance instance)
		{
			AssertNotMainScheduler();

			if (instance.FfmpegProcess.HasExited && !instance.HasTriedToReconnect)
			{
				Log.Debug("Connection to stream lost, retrying...");
				instance.HasTriedToReconnect = true;
				var newInstance = StartFfmpegProcessIcy(instance.ReconnectUrl).Result;
				if (newInstance.Ok)
				{
					newInstance.Value.HasTriedToReconnect = true;
					return (true, false);
				}
				else
				{
					Log.Debug("Retry failed {0}", newInstance.Error);
					return (false, true);
				}
			}
			return (false, false);
		}

		private R<FfmpegInstance, string> SetPosition(TimeSpan value)
		{
			if (value < TimeSpan.Zero)
				throw new ArgumentOutOfRangeException(nameof(value));
			var instance = ffmpegInstance;
			if (instance is null)
				return "No instance running";
			if (instance.IsIcyStream)
				return "Cannot seek icy stream";
			var lastLink = instance.ReconnectUrl;
			if (lastLink is null)
				return "No current url active";
			return StartFfmpegProcess(lastLink, value);
		}

		private R<FfmpegInstance, string> StartFfmpegProcess(string url, TimeSpan? offsetOpt)
		{
			StopFfmpegProcess();
			Log.Trace("Start request {0}", url);

			var offset = offsetOpt ?? TimeSpan.Zero;
			var arguments = FfmpegArguments.ForUrl(url, offset);

			var newInstance = new FfmpegInstance(
				createProcess(),
				url,
				new PreciseAudioTimer(this)
				{
					SongPositionOffset = offset,
				});

			return StartFfmpegProcessInternal(newInstance, arguments);
		}

		private async Task<R<FfmpegInstance, string>> StartFfmpegProcessIcy(string url)
		{
			StopFfmpegProcess();
			Log.Trace("Start icy-stream request {0}", url);

			try
			{
				var response = await WebWrapper
					.Request(url)
					.WithHeader("Icy-MetaData", "1")
					.UnsafeResponse();

				if (!int.TryParse(response.Headers.GetSingle("icy-metaint"), out var metaint) || metaint <= 0)
				{
					response.Dispose();
					return "Invalid icy stream tags";
				}

				try
				{
					var stream = await response.Content.ReadAsStreamAsync();
					return StartIcyStream(url, stream, metaint, response);
				}
				catch
				{
					response.Dispose();
					throw;
				}
			}
			catch (Exception ex)
			{
				var error = $"Unable to create icy-stream ({ex.Message})";
				Log.Warn(ex, error);
				return error;
			}
		}

		// Own the supplied stream (and optional HTTP response) on every path.
		// The reader must not consume input before the child has started.
		internal R<FfmpegInstance, string> StartIcyStream(string url, Stream stream, int metaint, IDisposable? owner = null)
		{
			if (metaint <= 0)
			{
				try { stream.Dispose(); } finally { owner?.Dispose(); }
				return "Invalid icy stream tags";
			}

			FfmpegInstance instance;
			try
			{
				instance = new FfmpegInstance(createProcess(), url, new PreciseAudioTimer(this), stream, metaint, owner)
				{
					OnMetaUpdated = e => OnSongUpdated?.Invoke(this, e),
				};
			}
			catch
			{
				try { stream.Dispose(); } finally { owner?.Dispose(); }
				throw;
			}
			return StartFfmpegProcessInternal(instance, FfmpegArguments.ForIcy());
		}

		private R<FfmpegInstance, string> StartFfmpegProcessInternal(FfmpegInstance instance, IReadOnlyList<string> arguments)
		{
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

				var oldInstance = Interlocked.Exchange(ref ffmpegInstance, instance);
				oldInstance?.Close();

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
				instance.Close();
				StopFfmpegProcess();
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
			var oldInstance = Interlocked.Exchange(ref ffmpegInstance, null);
			if (oldInstance != null)
			{
				oldInstance.OnMetaUpdated = null;
				oldInstance.Close();
			}
		}

		private TimeSpan? GetCurrentSongLength() => ffmpegInstance?.ParsedSongLength;

		private void AssertNotMainScheduler()
		{
			if (TaskScheduler.Current == scheduler)
				throw new Exception("Cannot read on own scheduler. Throwing to prevent deadlock");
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

			public Action<SongInfoChanged>? OnMetaUpdated;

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

				int errorCount = 0;
				var buffer = new byte[Math.Max(ReadBufferSize, IcyMaxMeta)];
				int readCount = 0;

				while (!Closed)
				{
					try
					{
						while (readCount < IcyMetaInt)
						{
							int read = IcyStream.Read(buffer, 0, Math.Min(ReadBufferSize, IcyMetaInt - readCount));
							if (read == 0)
							{
								Close();
								return;
							}
							readCount += read;
							FfmpegProcess.Input.Write(buffer, 0, read);
							errorCount = 0;
						}
						readCount = 0;

						var metaByte = IcyStream.ReadByte();
						if (metaByte < 0)
						{
							Close();
							return;
						}

						if (metaByte > 0)
						{
							metaByte *= 16;
							while (readCount < metaByte)
							{
								int read = IcyStream.Read(buffer, 0, metaByte - readCount);
								if (read == 0)
								{
									Close();
									return;
								}
								readCount += read;
							}
							readCount = 0;

							var metaString = Tools.Utf8Encoder.GetString(buffer, 0, metaByte).TrimEnd('\0');
							Log.Debug("Meta: {0}", metaString);
							OnMetaUpdated?.Invoke(ParseIcyMeta(metaString));
						}
					}
					catch (Exception ex)
					{
						errorCount++;
						if (errorCount >= 50)
						{
							Log.Error(ex, "Failed too many times trying to access ffmpeg. Closing stream.");
							Close();
							return;
						}

						if (ex is InvalidOperationException)
						{
							Log.Debug(ex, "Waiting for ffmpeg");
							Thread.Sleep(100);
						}
						else
						{
							Log.Debug(ex, "Stream read/write error");
						}
					}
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