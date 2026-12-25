// Licensed under the Open Software License v. 3.0.
using System;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.Win32.SafeHandles;
using TSLib;
using TSLib.Audio;

namespace TS3AudioBot.Audio
{
	internal static class NativeOpusEncoder
	{
		internal const string BackendVariable = "MSSV_OPUS_ENCODER_BACKEND";
		private static readonly string? Mode = System.Environment.GetEnvironmentVariable(BackendVariable);
		private static readonly Lazy<Exports> Api = new Lazy<Exports>(() => new Exports());
		private static int firstNativePacket;
		internal static bool IsNativeRequested => Mode == "native";

		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint Version();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Create(uint channels, int bitrate, out IntPtr stream);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate void Destroy(IntPtr stream);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int SetBitrate(IntPtr stream, int bitrate);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Push(IntPtr stream, ref byte input, uint inputSize, out uint consumed,
			ref byte output, uint capacity, out uint packetSize);

		private sealed class Exports
		{
			internal readonly Create Open;
			internal readonly Destroy Close;
			internal readonly SetBitrate Set;
			internal readonly Push Write;

			internal Exports()
			{
				if (!BitConverter.IsLittleEndian)
					throw new PlatformNotSupportedException("Native Opus requires little-endian PCM");
				var handle = NativeSessionLibrary.GetHandle();
				T Get<T>(string name) where T : Delegate =>
					Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(handle, name));
				if (Get<Version>("mssv_opus_abi_version")() != 1)
					throw new InvalidOperationException("Native Opus ABI mismatch");
				Open = Get<Create>("mssv_opus_create");
				Close = Get<Destroy>("mssv_opus_destroy");
				Set = Get<SetBitrate>("mssv_opus_set_bitrate");
				Write = Get<Push>("mssv_opus_push");
			}
		}

		private sealed class StreamHandle : SafeHandleZeroOrMinusOneIsInvalid
		{
			private readonly Destroy destroy;
			internal StreamHandle(IntPtr value, Destroy destroy) : base(true)
			{
				this.destroy = destroy;
				SetHandle(value);
			}
			protected override bool ReleaseHandle() { destroy(handle); return true; }
		}

		private sealed class PacketStream : IOpusPacketStream
		{
			private readonly object gate = new object();
			private readonly Exports api;
			private readonly StreamHandle stream;
			private readonly bool reportPackets;
			private int bitrate;
			private bool failed;

			internal PacketStream(Codec codec, int bitrate, bool reportPackets)
			{
				if (codec != Codec.OpusVoice && codec != Codec.OpusMusic)
					throw new ArgumentOutOfRangeException(nameof(codec));
				ValidateBitrate(bitrate);
				api = Api.Value;
				this.reportPackets = reportPackets;
				int status = api.Open(codec == Codec.OpusVoice ? 1u : 2u, bitrate, out var value);
				if (status != 0 || value == IntPtr.Zero)
				{
					if (value != IntPtr.Zero) api.Close(value);
					throw new InvalidOperationException("Native Opus stream creation failed");
				}
				try { stream = new StreamHandle(value, api.Close); }
				catch { api.Close(value); throw; }
				this.bitrate = bitrate;
			}

			private static void ValidateBitrate(int value)
			{
				if (value < 1000 || value > 255000)
					throw new ArgumentOutOfRangeException(nameof(value));
			}

			private void RequireOpen()
			{
				if (stream.IsClosed) throw new ObjectDisposedException(nameof(PacketStream));
				if (failed) throw new InvalidOperationException("Native Opus stream is failed");
			}

			public int Bitrate
			{
				get { lock (gate) { RequireOpen(); return bitrate; } }
				set
				{
					ValidateBitrate(value);
					lock (gate)
					{
						RequireOpen();
						if (api.Set(stream.DangerousGetHandle(), value) != 0)
						{
							failed = true;
							throw new InvalidOperationException("Native Opus bitrate change failed");
						}
						bitrate = value;
					}
				}
			}

			public int Push(ReadOnlySpan<byte> input, Span<byte> output, out int consumed)
			{
				if (input.IsEmpty || input.Length > 1024 * 1024 || output.Length < 1275)
					throw new ArgumentException("Invalid native Opus buffer");
				lock (gate)
				{
					RequireOpen();
					int status = api.Write(stream.DangerousGetHandle(), ref MemoryMarshal.GetReference(input),
						(uint)input.Length, out uint used, ref MemoryMarshal.GetReference(output),
						(uint)output.Length, out uint size);
					if (used == 0 || used > (uint)input.Length ||
						!((status == 0 && size == 0) || (status == 1 && size > 0 && size <= 1275)))
					{
						failed = true;
						throw new InvalidOperationException("Native Opus packet processing failed");
					}
					consumed = (int)used;
					if (status == 1 && reportPackets && Volatile.Read(ref firstNativePacket) == 0 &&
						Interlocked.Exchange(ref firstNativePacket, 1) == 0)
						Console.WriteLine("MSSV_NATIVE_OPUS_PACKET_PROCESSED");
					return (int)size;
				}
			}

			public void Dispose() { lock (gate) stream.Dispose(); }
		}

		internal static EncoderPipe CreateNativePipe(Codec codec, int bitrate, bool reportPackets = false)
		{
			var stream = new PacketStream(codec, bitrate, reportPackets);
			try { return new EncoderPipe(codec, stream); }
			catch { stream.Dispose(); throw; }
		}

		internal static bool PreflightConfigured()
		{
			if (Mode == null || Mode == "managed") return false;
			if (!IsNativeRequested) throw new InvalidOperationException("Unsupported Opus encoder backend");
			foreach (var codec in new[] { Codec.OpusVoice, Codec.OpusMusic })
			{
				using var stream = new PacketStream(codec, 32768, false);
				var pcm = new byte[codec == Codec.OpusVoice ? 1920 : 3840];
				var output = new byte[1275];
				if (stream.Push(pcm, output, out int consumed) <= 0 || consumed != pcm.Length)
					throw new InvalidOperationException("Native Opus preflight failed");
			}
			return true;
		}

		internal static EncoderPipe CreatePipe(Codec codec, int bitrate)
		{
			if (IsNativeRequested) return CreateNativePipe(codec, bitrate, reportPackets: true);
			if (Mode != null && Mode != "managed") throw new InvalidOperationException("Unsupported Opus encoder backend");
			var pipe = new EncoderPipe(codec);
			try { pipe.Bitrate = bitrate; return pipe; }
			catch { pipe.Dispose(); throw; }
		}
	}
}
