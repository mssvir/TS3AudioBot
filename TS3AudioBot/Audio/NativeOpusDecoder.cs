// Licensed under the Open Software License v. 3.0.
using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using TSLib;
using TSLib.Audio;

namespace TS3AudioBot.Audio
{
	// Explicit opt-in boundary only. No receive consumer is enabled by this
	// class; callers must retain the existing trusted native library pin.
	internal static class NativeOpusDecoder
	{
		private static readonly Lazy<Exports> Api = new Lazy<Exports>(() => new Exports());
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint Version();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Create(uint channels, out IntPtr decoder);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate void Destroy(IntPtr decoder);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int DecodePacket(IntPtr decoder, ref byte packet, uint packetSize,
			ref byte pcm, uint capacity, out uint pcmSize);

		private sealed class Exports
		{
			internal readonly Create Open;
			internal readonly Destroy Close;
			internal readonly DecodePacket Decode;
			internal Exports()
			{
				if (!BitConverter.IsLittleEndian)
					throw new PlatformNotSupportedException("Native Opus requires little-endian PCM");
				var handle = NativeSessionLibrary.GetHandle();
				T Get<T>(string name) where T : Delegate =>
					Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(handle, name));
				if (Get<Version>("mssv_opus_abi_version")() != 1)
					throw new InvalidOperationException("Native Opus ABI mismatch");
				Open = Get<Create>("mssv_opus_decoder_create");
				Close = Get<Destroy>("mssv_opus_decoder_destroy");
				Decode = Get<DecodePacket>("mssv_opus_decode");
			}
		}

		private sealed class DecoderHandle : SafeHandleZeroOrMinusOneIsInvalid
		{
			private readonly Destroy destroy;
			internal DecoderHandle(IntPtr value, Destroy destroy) : base(true)
			{
				this.destroy = destroy;
				SetHandle(value);
			}
			protected override bool ReleaseHandle() { destroy(handle); return true; }
		}

		private sealed class PacketDecoder : IOpusPcmDecoder
		{
			private readonly Exports api;
			private readonly DecoderHandle decoder;
			private readonly object gate = new object();
			private bool failed;

			internal PacketDecoder(Codec codec)
			{
				if (codec != Codec.OpusVoice && codec != Codec.OpusMusic)
					throw new ArgumentOutOfRangeException(nameof(codec));
				api = Api.Value;
				int status = api.Open(codec == Codec.OpusVoice ? 1u : 2u, out var value);
				if (status != 0 || value == IntPtr.Zero)
				{
					if (value != IntPtr.Zero) api.Close(value);
					throw new InvalidOperationException("Native Opus decoder creation failed");
				}
				try { decoder = new DecoderHandle(value, api.Close); }
				catch { api.Close(value); throw; }
			}

			public int Decode(ReadOnlySpan<byte> packet, Span<byte> stereoPcm)
			{
				lock (gate)
				{
					if (decoder.IsClosed) throw new ObjectDisposedException(nameof(PacketDecoder));
					if (failed) throw new InvalidOperationException("Native Opus decoder is failed");
					if (packet.IsEmpty) return 0;
					if (packet.Length > 4096 || stereoPcm.Length < 8192 || packet.Overlaps(stereoPcm))
						throw new ArgumentException("Invalid native Opus decoder buffer");
					int status = api.Decode(decoder.DangerousGetHandle(), ref MemoryMarshal.GetReference(packet),
						(uint)packet.Length, ref MemoryMarshal.GetReference(stereoPcm), (uint)stereoPcm.Length, out uint size);
					if (status != 1 || size == 0 || size > 8192 || size % 4 != 0)
					{
						failed = true;
						throw new InvalidOperationException("Native Opus packet decode failed");
					}
					return (int)size;
				}
			}

			public void Dispose() { lock (gate) decoder.Dispose(); }
		}

		internal static DecoderPipe CreateNativePipe() => new DecoderPipe(codec => new PacketDecoder(codec));
	}
}
