// Licensed under the Open Software License v. 3.0.

using System;
using System.Runtime.InteropServices;
using System.Threading;
using TSLib.Audio;

namespace TS3AudioBot.Audio
{
	internal static class NativePcmGain
	{
		internal const string BackendVariable = "MSSV_PCM_GAIN_BACKEND";
		private const int MaximumBytes = 1024 * 1024;
		private static readonly string? Mode = System.Environment.GetEnvironmentVariable(BackendVariable);
		private static readonly Lazy<NativeAdjust?> Selected = new Lazy<NativeAdjust?>(LoadConfigured);
		private static int firstNativeFrame;

		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint AbiVersion();

		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int NativeAdjust(ref byte pcm, uint length, float gain);

		internal static bool IsNativeRequested => Mode == "native";
		internal static bool PreflightConfigured() => Selected.Value != null;
		internal static VolumePipe CreatePipe() => Selected.Value is NativeAdjust adjust
			? new VolumePipe((data, gain) => Apply(adjust, data, gain))
			: new VolumePipe();

		private static NativeAdjust? LoadConfigured()
		{
			if (Mode == null || Mode == "managed")
				return null;
			if (!IsNativeRequested || !BitConverter.IsLittleEndian)
				throw new InvalidOperationException("Unsupported PCM gain backend");

			var handle = NativeSessionLibrary.GetHandle();
			var version = Marshal.GetDelegateForFunctionPointer<AbiVersion>(NativeLibrary.GetExport(handle, "mssv_pcm_abi_version"));
			if (version() != 1)
				throw new InvalidOperationException("Native PCM gain ABI mismatch");
			var adjust = Marshal.GetDelegateForFunctionPointer<NativeAdjust>(NativeLibrary.GetExport(handle, "mssv_pcm_adjust_volume"));
			foreach (float gain in new[] { 0.55f, 1.75f })
			{
				byte[] data = { 0x00, 0x80, 0xff, 0xff, 0, 0, 3, 0, 0xff, 0x7f, 0x12, 0x34, 0x42, 0x80, 0xfe, 0x7f, 9, 0, 0x5a };
				var expected = (byte[])data.Clone();
				VolumePipe.AdjustVolume(expected.AsSpan(0, 18), gain);
				if (adjust(ref data[0], 18, gain) != 0 || !data.AsSpan().SequenceEqual(expected))
					throw new InvalidOperationException("Native PCM gain preflight output mismatch");
			}
			return adjust;
		}

		private static void Apply(NativeAdjust adjust, Span<byte> data, float gain)
		{
			// Preserve the managed fast paths and its treatment of partial samples
			// and gains outside the native ABI contract.
			if (data.IsEmpty || data.Length > MaximumBytes || (data.Length & 1) != 0 ||
				gain == 0 || gain == 1 || gain < 0 || !float.IsFinite(gain))
			{
				VolumePipe.AdjustVolume(data, gain);
				return;
			}
			if (adjust(ref MemoryMarshal.GetReference(data), (uint)data.Length, gain) != 0)
				throw new InvalidOperationException("Native PCM gain rejected a valid frame");
			if (Volatile.Read(ref firstNativeFrame) == 0 && Interlocked.Exchange(ref firstNativeFrame, 1) == 0)
				Console.WriteLine("MSSV_NATIVE_PCM_GAIN_FRAME_PROCESSED");
		}
	}
}
