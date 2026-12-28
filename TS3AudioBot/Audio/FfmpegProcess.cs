// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Licensed under the Open Software License v. 3.0.

using System;
using System.Diagnostics;
using System.Collections.Generic;
using System.IO;
using TS3AudioBot.Helper;
using TSLib.Helper;

namespace TS3AudioBot.Audio
{
	// A session owns one process and its redirected streams for its entire lifetime.
	internal interface IFfmpegProcess : IDisposable
	{
		bool HasExited { get; }
		Stream Input { get; }
		Stream Output { get; }
		void Start(string executable, IReadOnlyList<string> arguments, Action<string> onErrorLine);
		void BeginErrorRead();
	}

	internal enum FfmpegProcessMode
	{
		Managed,
		NativeCanary,
		NativeCanaryWithManagedFallback,
	}

	internal static class FfmpegProcessFactory
	{
		// Service-level selection is immutable for the process lifetime. Missing
		// configuration keeps the existing managed backend. An explicit native
		// request never falls back to managed after a failed preflight or start.
		internal const string BackendVariable = "MSSV_FFMPEG_BACKEND";
		private static readonly Lazy<FfmpegProcessMode> Configured =
			new Lazy<FfmpegProcessMode>(() => ParseConfiguredMode(
				System.Environment.GetEnvironmentVariable(BackendVariable)));

		internal static FfmpegProcessMode ConfiguredMode => Configured.Value;

		internal static FfmpegProcessMode ParseConfiguredMode(string? value)
		{
			if (value == null || value == "managed")
				return FfmpegProcessMode.Managed;
			if (value == "native")
				return FfmpegProcessMode.NativeCanary;
			throw new ArgumentException("Invalid FFmpeg backend selection");
		}

		internal const string SessionLimitVariable = "MSSV_NATIVE_SESSION_LIMIT";
		private static readonly Lazy<bool> NativeServiceReady = new Lazy<bool>(() =>
		{
			uint limit = ParseSessionLimit(System.Environment.GetEnvironmentVariable(SessionLimitVariable));
			NativeFfmpegSession.Preflight();
			NativeFfmpegSession.ConfigureServiceLimit(limit);
			return true;
		});

		internal static uint ParseSessionLimit(string? value)
		{
			if (value == null)
				return 32;
			if (!uint.TryParse(value, System.Globalization.NumberStyles.None,
				System.Globalization.CultureInfo.InvariantCulture, out uint limit)
				|| limit == 0 || limit > 256)
				throw new ArgumentException("Invalid native FFmpeg session limit");
			return limit;
		}

		internal static FfmpegProcessMode PreflightConfigured()
		{
			var mode = ConfiguredMode;
			if (mode == FfmpegProcessMode.NativeCanary)
				_ = NativeServiceReady.Value;
			return mode;
		}

		internal static IFfmpegProcess CreateConfigured()
		{
			var mode = PreflightConfigured();
			return Create(mode, () => new NativeFfmpegProcess());
		}

		// A native factory is supplied only after a pre-spawn capability check.
		// Never retry a failed native creation/start with a second managed process.
		public static IFfmpegProcess Create(FfmpegProcessMode mode, Func<IFfmpegProcess>? nativeFactory = null)
		{
			switch (mode)
			{
				case FfmpegProcessMode.Managed:
					return new ManagedFfmpegProcess();
				case FfmpegProcessMode.NativeCanary:
					return nativeFactory?.Invoke() ?? throw new InvalidOperationException("Native FFmpeg process backend unavailable");
				case FfmpegProcessMode.NativeCanaryWithManagedFallback:
					return nativeFactory == null ? new ManagedFfmpegProcess() : nativeFactory();
				default:
					throw new ArgumentOutOfRangeException(nameof(mode));
			}
		}
	}

	internal sealed class ManagedFfmpegProcess : IFfmpegProcess
	{
		private readonly Process process = new Process();
		public bool HasExited => process.HasExitedSafe();
		public Stream Input => process.StandardInput.BaseStream;
		public Stream Output => process.StandardOutput.BaseStream;

		public void Start(string executable, IReadOnlyList<string> arguments, Action<string> onErrorLine)
		{
			process.StartInfo = new ProcessStartInfo
			{
				FileName = executable,
				RedirectStandardOutput = true,
				RedirectStandardInput = true,
				RedirectStandardError = true,
				UseShellExecute = false,
				CreateNoWindow = true,
			};
			foreach (var argument in arguments)
				process.StartInfo.ArgumentList.Add(argument);
			process.EnableRaisingEvents = true;
			process.ErrorDataReceived += (_, e) =>
			{
				if (e.Data != null)
					onErrorLine(e.Data);
			};
			process.Start();
		}

		public void BeginErrorRead() => process.BeginErrorReadLine();

		public void Dispose()
		{
			// Preserve the managed path's existing best-effort cleanup.
			try { if (!process.HasExitedSafe()) process.Kill(); } catch { }
			try { process.CancelErrorRead(); } catch { }
			try { process.StandardInput.Dispose(); } catch { }
			try { process.StandardOutput.Dispose(); } catch { }
			try { process.Dispose(); } catch { }
		}
	}
}
