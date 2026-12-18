// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Licensed under the Open Software License v. 3.0.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Threading;

namespace TS3AudioBot.Audio
{
	// Experimental explicit canary adapter. No production constructor selects it.
	// Only the currently consumed Duration metadata is forwarded; raw stderr is
	// deliberately not part of the native ABI.
	internal sealed class NativeFfmpegProcess : IFfmpegProcess
	{
		private static readonly NLog.Logger Log = NLog.LogManager.GetCurrentClassLogger();
		private readonly object sync = new object();
		private NativeFfmpegSession? session;
		private Stream? input;
		private Stream? output;
		private Action<string>? onDuration;
		private bool startAttempted;
		private bool readerStarted;
		private bool disposed;

		public bool HasExited
		{
			get
			{
				lock (sync)
					return disposed || session == null || session.HasExited;
			}
		}

		public Stream Input
		{
			get
			{
				lock (sync)
				{
					EnsureNotDisposed();
					return input ?? throw new InvalidOperationException("Native FFmpeg has not started");
				}
			}
		}

		public Stream Output
		{
			get
			{
				lock (sync)
				{
					EnsureNotDisposed();
					return output ?? throw new InvalidOperationException("Native FFmpeg has not started");
				}
			}
		}

		public void Start(string executable, IReadOnlyList<string> arguments, Action<string> onErrorLine)
		{
			if (onErrorLine == null)
				throw new ArgumentNullException(nameof(onErrorLine));
			lock (sync)
			{
				EnsureNotDisposed();
				if (startAttempted)
					throw new InvalidOperationException("A native FFmpeg session can only be started once");
				startAttempted = true;

				var opened = NativeFfmpegSession.Open(executable, arguments);
				Stream? stdin = null;
				Stream? stdout = null;
				try
				{
					stdin = opened.TakeInput();
					stdout = opened.TakeOutput();
					session = opened;
					input = stdin;
					output = stdout;
					onDuration = onErrorLine;
				}
				catch
				{
					// Stop the child before closing the independently owned streams.
					try { opened.Dispose(); } catch { }
					try { stdin?.Dispose(); } catch { }
					try { stdout?.Dispose(); } catch { }
					throw;
				}
			}
		}

		public void BeginErrorRead()
		{
			lock (sync)
			{
				EnsureNotDisposed();
				if (session == null)
					throw new InvalidOperationException("Native FFmpeg has not started");
				if (readerStarted)
					throw new InvalidOperationException("Native metadata observation has already started");
				readerStarted = true;
				new Thread(ObserveDuration)
				{
					IsBackground = true,
					Name = "NativeFfmpegDuration",
				}.Start();
			}
		}

		private void ObserveDuration()
		{
			try
			{
				lock (sync)
				{
					while (!disposed && session != null)
					{
						var duration = session.Duration;
						bool exited = duration == null && session.HasExited;
						if (exited)
							duration = session.Duration; // Natural reaping retains the final value.
						if (duration != null)
						{
							// The production reference callback only parses this single line.
							// Serialize its delivery with Dispose; do not expose raw metadata.
							onDuration?.Invoke(FormatDuration(duration.Value));
							return;
						}
						if (exited)
							return;
						Monitor.Wait(sync, 100);
					}
				}
			}
			catch (Exception)
			{
				Log.Warn("Native FFmpeg duration observation failed");
			}
		}

		internal static string FormatDuration(TimeSpan duration)
		{
			if (duration < TimeSpan.Zero)
				throw new ArgumentOutOfRangeException(nameof(duration));
			return string.Format(CultureInfo.InvariantCulture,
				"Duration: {0:00}:{1:00}:{2:00}.{3:00}",
				(long)duration.TotalHours, duration.Minutes, duration.Seconds, duration.Milliseconds / 10);
		}

		private void EnsureNotDisposed()
		{
			if (disposed)
				throw new ObjectDisposedException(nameof(NativeFfmpegProcess));
		}

		public void Dispose()
		{
			NativeFfmpegSession? owned;
			Stream? stdin;
			Stream? stdout;
			lock (sync)
			{
				if (disposed)
					return;
				disposed = true;
				owned = session;
				stdin = input;
				stdout = output;
				session = null;
				input = null;
				output = null;
				onDuration = null;
				Monitor.PulseAll(sync);
			}
			// Do not hold the adapter lock while stopping the native process.
			// Stop the owned group first so blocked pipe readers/writers can finish.
			try { owned?.Stop(); }
			catch (Exception) { Log.Warn("Native FFmpeg cleanup was not confirmed"); }
			finally
			{
				try { owned?.Dispose(); } catch { }
				try { stdin?.Dispose(); } catch { }
				try { stdout?.Dispose(); } catch { }
			}
		}
	}
}
