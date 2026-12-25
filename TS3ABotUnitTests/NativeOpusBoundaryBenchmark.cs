// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using TS3AudioBot.Audio;
using TSLib;
using TSLib.Audio;
using TSLib.Audio.Opus;

namespace TS3ABotUnitTests
{
	[TestFixture]
	[Category("ResourceBenchmark")]
	public class NativeOpusBoundaryBenchmark
	{
		private const int WarmupFrames = 32;
		private const int MeasuredFrames = 256;
		private const int PacketCapacity = 1275;

		// Linux 64-bit time_t and long; all measurements run on the calling thread.
		[StructLayout(LayoutKind.Sequential)]
		private struct Timespec { public long Seconds; public long Nanoseconds; }

		[DllImport("libc", EntryPoint = "clock_gettime", SetLastError = true)]
		private static extern int ClockGetTime(int clock, out Timespec value);

		private static long ThreadCpuNanoseconds()
		{
			const int ClockThreadCpuTime = 3;
			if (ClockGetTime(ClockThreadCpuTime, out var value) != 0 || value.Seconds < 0 ||
				value.Nanoseconds < 0 || value.Nanoseconds >= 1000000000)
				throw new InvalidOperationException("Thread CPU clock unavailable");
			return checked(value.Seconds * 1000000000L + value.Nanoseconds);
		}

		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint Version();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate IntPtr CodecVersionString();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Create(uint channels, int bitrate, out IntPtr stream);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate void Destroy(IntPtr stream);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Push(IntPtr stream, IntPtr input, uint inputSize, out uint consumed,
			IntPtr output, uint capacity, out uint packetSize);

		private static T Export<T>(string name) where T : Delegate =>
			Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(NativeSessionLibrary.GetHandle(), name));

		private sealed class DigestSink : IAudioPassiveConsumer
		{
			public bool Active => true;
			public int Packets { get; private set; }
			public int Bytes { get; private set; }
			public ulong Digest { get; private set; }
			public void Reset()
			{
				Packets = 0;
				Bytes = 0;
				Digest = 14695981039346656037UL;
			}
			public void Write(Span<byte> data, Meta meta)
			{
				// Identical bounded sink work in both paths. Include packet
				// boundaries; this checksum is not a substitute for byte parity.
				unchecked
				{
					++Packets;
					Bytes += data.Length;
					Digest = (Digest ^ (uint)data.Length) * 1099511628211UL;
					foreach (byte value in data)
						Digest = (Digest ^ value) * 1099511628211UL;
				}
			}
		}

		private sealed class Sample
		{
			public long AllocatedBytes;
			public double ElapsedMicroseconds;
			public double ThreadCpuMicroseconds;
			public int Packets;
			public int Bytes;
			public ulong Digest;
		}

		private static void Feed(Action<int, int> write, int offset, int bytes, int chunkSize)
		{
			while (bytes != 0)
			{
				int count = Math.Min(bytes, chunkSize);
				write(offset, count);
				offset += count;
				bytes -= count;
			}
		}

		private static Sample Measure(Action<int, int> write, DigestSink sink, int frameBytes, int chunkSize)
		{
			Feed(write, 0, WarmupFrames * frameBytes, chunkSize);
			sink.Reset();
			long before = GC.GetAllocatedBytesForCurrentThread();
			long start = Stopwatch.GetTimestamp();
			long cpuStart = ThreadCpuNanoseconds();
			Feed(write, WarmupFrames * frameBytes, MeasuredFrames * frameBytes, chunkSize);
			long cpu = ThreadCpuNanoseconds() - cpuStart;
			long elapsed = Stopwatch.GetTimestamp() - start;
			long allocated = GC.GetAllocatedBytesForCurrentThread() - before;
			return new Sample {
				AllocatedBytes = allocated,
				ElapsedMicroseconds = elapsed * 1000000.0 / Stopwatch.Frequency,
				ThreadCpuMicroseconds = cpu / 1000.0,
				Packets = sink.Packets,
				Bytes = sink.Bytes,
				Digest = sink.Digest
			};
		}

		private static Sample Managed(Codec codec, int bitrate, byte[] pcm, int frameBytes, int chunkSize)
		{
			using var pipe = new EncoderPipe(codec) { Bitrate = bitrate };
			var sink = new DigestSink();
			pipe.OutStream = sink;
			var meta = new Meta();
			return Measure((offset, count) => pipe.Write(pcm.AsSpan(offset, count), meta),
				sink, frameBytes, chunkSize);
		}

		private static Sample Native(Codec codec, int channels, int bitrate, byte[] pcm, int frameBytes, int chunkSize)
		{
			var create = Export<Create>("mssv_opus_create");
			var destroy = Export<Destroy>("mssv_opus_destroy");
			var push = Export<Push>("mssv_opus_push");
			Assert.AreEqual(0, create((uint)channels, bitrate, out var stream));
			Assert.AreNotEqual(IntPtr.Zero, stream);
			try
			{
				var packet = new byte[PacketCapacity];
				var sink = new DigestSink();
				var meta = new Meta { Codec = codec };
				var inputPin = GCHandle.Alloc(pcm, GCHandleType.Pinned);
				try
				{
					var outputPin = GCHandle.Alloc(packet, GCHandleType.Pinned);
					try
					{
						var input = inputPin.AddrOfPinnedObject();
						var output = outputPin.AddrOfPinnedObject();
						void Write(int offset, int count)
						{
							while (count != 0)
							{
								int status = push(stream, IntPtr.Add(input, offset), (uint)count,
									out uint consumed, output, PacketCapacity, out uint size);
								if (consumed == 0 || consumed > (uint)count)
									throw new InvalidOperationException("Native Opus did not consume valid input");
								if (status == 1 && size > 0 && size <= PacketCapacity)
									sink.Write(packet.AsSpan(0, (int)size), meta);
								else if (status != 0 || size != 0)
									throw new InvalidOperationException("Native Opus rejected benchmark input");
								offset += (int)consumed;
								count -= (int)consumed;
							}
						}
						return Measure(Write, sink, frameBytes, chunkSize);
					}
					finally { outputPin.Free(); }
				}
				finally { inputPin.Free(); }
			}
			finally { destroy(stream); }
		}

		[TestCase(Codec.OpusVoice, 1)]
		[TestCase(Codec.OpusVoice, 137)]
		[TestCase(Codec.OpusVoice, 8)]
		[TestCase(Codec.OpusMusic, 1)]
		[TestCase(Codec.OpusMusic, 137)]
		[TestCase(Codec.OpusMusic, 8)]
		public void MatchedBoundarySamples(Codec codec, int fragmentMode)
		{
			// NUnit Adapter 3.17 does not select an Explicit fixture with the
			// existing VSTest class filter. Keep opt-in via the process gate.
			if (Environment.GetEnvironmentVariable("MSSV_BENCH_OPUS_BOUNDARY") != "1")
				Assert.Ignore("Explicit isolated Opus benchmark opt-in required");
			Assert.IsTrue(RuntimeInformation.IsOSPlatform(OSPlatform.Linux) && BitConverter.IsLittleEndian &&
				(RuntimeInformation.ProcessArchitecture == Architecture.X64 || RuntimeInformation.ProcessArchitecture == Architecture.Arm64));
			Assert.AreEqual("1", Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SESSION"));
			Assert.AreEqual("1", Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_OPUS"));
			Assert.AreEqual("1", Environment.GetEnvironmentVariable("MSSV_BENCH_OPUS_BOUNDARY"));
			Assert.AreEqual(1u, Export<Version>("mssv_opus_abi_version")());
			var import = typeof(NativeMethods).GetMethod("opus_get_version_string",
				BindingFlags.NonPublic | BindingFlags.Static);
			Assert.IsNotNull(import);
			var managedAddress = (IntPtr)import.Invoke(null, null);
			Assert.AreNotEqual(IntPtr.Zero, managedAddress);
			Assert.AreEqual(managedAddress, Export<CodecVersionString>("mssv_opus_codec_version_string")());

			int channels = codec == Codec.OpusVoice ? 1 : 2;
			int bitrate = channels == 1 ? 16384 : 32768;
			int frameBytes = 960 * channels * 2;
			int chunkSize = fragmentMode == 137 ? 137 : fragmentMode * frameBytes;
			var pcm = new byte[(WarmupFrames + MeasuredFrames) * frameBytes];
			new Random(7819).NextBytes(pcm);
			// Prime both code paths before the reported ABBA samples.
			Managed(codec, bitrate, pcm, frameBytes, chunkSize);
			Native(codec, channels, bitrate, pcm, frameBytes, chunkSize);
			Sample reference = null;
			// Balanced ABBA then BAAB, so each backend occupies each position.
			foreach (bool native in new[] { false, true, true, false, true, false, false, true })
			{
				var sample = native
					? Native(codec, channels, bitrate, pcm, frameBytes, chunkSize)
					: Managed(codec, bitrate, pcm, frameBytes, chunkSize);
				Assert.AreEqual(MeasuredFrames, sample.Packets);
				Assert.Greater(sample.Bytes, 0);
				Assert.GreaterOrEqual(sample.AllocatedBytes, 0);
				Assert.Greater(sample.ThreadCpuMicroseconds, 0);
				Assert.GreaterOrEqual(sample.ElapsedMicroseconds + 1.0, sample.ThreadCpuMicroseconds);
				if (reference == null) reference = sample;
				Assert.AreEqual(reference.Bytes, sample.Bytes);
				Assert.AreEqual(reference.Digest, sample.Digest);
				TestContext.WriteLine(FormattableString.Invariant(
					$"MSSV_OPUS_BOUNDARY_CPU_SAMPLE backend={(native ? "native" : "managed")} channels={channels} chunk_bytes={chunkSize} frames={sample.Packets} packet_bytes={sample.Bytes} digest={sample.Digest:x16} elapsed_us={sample.ElapsedMicroseconds:F3} thread_cpu_us={sample.ThreadCpuMicroseconds:F3} managed_allocated_bytes={sample.AllocatedBytes}"));
			}
		}
	}
}
