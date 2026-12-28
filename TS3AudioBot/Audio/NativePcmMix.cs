// Licensed under the Open Software License v. 3.0.
using System;
using System.Runtime.InteropServices;
using TSLib.Audio;

namespace TS3AudioBot.Audio
{
	// Opt-in arithmetic only. Existing producer lifecycle, metadata, read
	// limits and single-producer bypass remain managed.
	internal static class NativePcmMix
	{
		internal const string BackendVariable = "MSSV_PCM_MIX_BACKEND";
		private static readonly string? Mode = System.Environment.GetEnvironmentVariable(BackendVariable);
		internal static bool IsNativeRequested => Mode == "native";
		private static readonly Lazy<Backend> Selected = new Lazy<Backend>(() => new Backend());

		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint Version();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Add(ref short pcm, ref int sum, uint samples);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Pack(ref int sum, ref short pcm, uint samples);

		private sealed class Backend : IPcmMergeBackend
		{
			private readonly Add add;
			private readonly Pack pack;
			internal Backend()
			{
				if (!BitConverter.IsLittleEndian)
					throw new PlatformNotSupportedException("Native PCM mix requires little-endian PCM");
				var handle = NativeSessionLibrary.GetHandle();
				T Export<T>(string name) where T : Delegate =>
					Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(handle, name));
				if (Export<Version>("mssv_pcm_mix_abi_version")() != 1)
					throw new InvalidOperationException("Native PCM mix ABI mismatch");
				add = Export<Add>("mssv_pcm_mix_accumulate");
				pack = Export<Pack>("mssv_pcm_mix_finish");
				short[] pcm = { 30000, -30000, 100, -100, 1, -1, 32767, -32768, 23 };
				var sum = new int[pcm.Length];
				Accumulate(pcm, sum);
				Accumulate(pcm, sum);
				Finish(sum, pcm);
				if (!pcm.AsSpan().SequenceEqual(new short[] { 32767, -32768, 200, -200, 2, -2, 32767, -32768, 46 }))
					throw new InvalidOperationException("Native PCM mix preflight mismatch");
			}
			public void Accumulate(ReadOnlySpan<short> pcm, Span<int> sum)
			{
				if (pcm.Length != sum.Length) throw new ArgumentException("PCM mix length mismatch");
				if (pcm.IsEmpty) return;
				if (add(ref MemoryMarshal.GetReference(pcm), ref MemoryMarshal.GetReference(sum), (uint)pcm.Length) != 0)
					throw new InvalidOperationException("Native PCM mix accumulation failed");
			}
			public void Finish(ReadOnlySpan<int> sum, Span<short> pcm)
			{
				if (pcm.Length != sum.Length) throw new ArgumentException("PCM mix length mismatch");
				if (pcm.IsEmpty) return;
				if (pack(ref MemoryMarshal.GetReference(sum), ref MemoryMarshal.GetReference(pcm), (uint)pcm.Length) != 0)
					throw new InvalidOperationException("Native PCM mix packing failed");
			}
		}

		internal static PassiveMergePipe CreateNativePipe() => new PassiveMergePipe(Selected.Value);
		internal static PassiveMergePipe CreatePipe()
		{
			if (Mode == null || Mode == "managed") return new PassiveMergePipe();
			if (!IsNativeRequested) throw new InvalidOperationException("Unsupported PCM mix backend");
			return CreateNativePipe();
		}
	}
}
