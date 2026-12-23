using NUnit.Framework;
using System;
using System.Collections.Generic;
using TSLib;
using TSLib.Audio;
using System.Runtime.InteropServices;
using System.Reflection;
using System.IO;
using System.Globalization;
using System.Security.Cryptography;
using TS3AudioBot.Audio;
using TSLib.Audio.Opus;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class NativeOpusParityTests
	{
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint Version();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate IntPtr CodecVersionString();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Create(uint channels, int bitrate, out IntPtr stream);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate void Destroy(IntPtr stream);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int SetBitrate(IntPtr stream, int bitrate);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Push(IntPtr stream, IntPtr input, uint inputSize, out uint consumed,
			IntPtr output, uint capacity, out uint packetSize);

		private static T Export<T>(string name) where T : Delegate =>
			Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(NativeSessionLibrary.GetHandle(), name));

		[SetUp]
		public void RequireExplicitOpus()
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux) ||
				Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SESSION") != "1" ||
				Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_OPUS") != "1")
				Assert.Ignore("Explicit pinned native Opus integration run required");
			Assert.IsTrue(BitConverter.IsLittleEndian);
			Assert.AreEqual(1u, Export<Version>("mssv_opus_abi_version")());
			// Call the actual managed P/Invoke (not a second library lookup),
			// then compare the borrowed address returned through the native wrapper.
			// Both calls must refer to the same live read-only version string.
			var import = typeof(NativeMethods).GetMethod("opus_get_version_string", BindingFlags.NonPublic | BindingFlags.Static);
			Assert.IsNotNull(import, "Managed codec import");
			var managedAddress = (IntPtr)import.Invoke(null, null);
			var nativeAddress = Export<CodecVersionString>("mssv_opus_codec_version_string")();
			Assert.AreNotEqual(IntPtr.Zero, managedAddress);
			Assert.AreEqual(managedAddress, nativeAddress, "Both wrappers must resolve the same loaded codec version address");
			TestContext.WriteLine("Managed libopus: " + NativeMethods.Info);
			TestContext.WriteLine("MSSV_OPUS_CODEC_IMAGE_SHA256=" + MappedCodecDigest(nativeAddress));
		}

		// The runner must protect the codec inode and dependency resolution.
		// Hash the actual mapped file, not a second candidate from a search path.
		private static string MappedCodecDigest(IntPtr address)
		{
			ulong target = unchecked((ulong)address.ToInt64());
			foreach (string line in File.ReadLines("/proc/self/maps"))
			{
				var fields = line.Split(new[] { ' ' }, 6, StringSplitOptions.RemoveEmptyEntries);
				if (fields.Length != 6) continue;
				var range = fields[0].Split('-');
				if (range.Length != 2 || !ulong.TryParse(range[0], NumberStyles.HexNumber, CultureInfo.InvariantCulture, out ulong start)
					|| !ulong.TryParse(range[1], NumberStyles.HexNumber, CultureInfo.InvariantCulture, out ulong end)
					|| target < start || target >= end) continue;
				string path = fields[5].TrimStart();
				Assert.IsTrue(fields[1].StartsWith("r-") && fields[4] != "0" && Path.IsPathRooted(path)
					&& !path.EndsWith(" (deleted)", StringComparison.Ordinal), "Codec version must reside in a live read-only file mapping");
				Assert.IsTrue(Path.GetFileName(path).StartsWith("libopus.so", StringComparison.Ordinal), "Expected mapped libopus image");
				using var file = File.OpenRead(path);
				using var hash = SHA256.Create();
				return Convert.ToHexString(hash.ComputeHash(file)).ToLowerInvariant();
			}
			Assert.Fail("No file mapping for codec version address");
			return string.Empty;
		}

		[TestCase(1, 16384)]
		[TestCase(2, 32768)]
		[TestCase(2, 255000)]
		public void FragmentedNativePacketsMatchManaged(int channels, int bitrate)
		{
			var create = Export<Create>("mssv_opus_create");
			var destroy = Export<Destroy>("mssv_opus_destroy");
			var push = Export<Push>("mssv_opus_push");
			Assert.AreEqual(0, create((uint)channels, bitrate, out var stream));
			Assert.AreNotEqual(IntPtr.Zero, stream);
			try
			{
				using var managed = OpusEncoder.Create(48000, channels,
					channels == 1 ? Application.Voip : Application.Audio);
				managed.Bitrate = bitrate;
				var pcm = new byte[960 * channels * 2];
				var expected = new byte[1275];
				var actual = new byte[1277];
				var random = new Random(9327);
				var pinInput = GCHandle.Alloc(pcm, GCHandleType.Pinned);
				try
				{
					var pinOutput = GCHandle.Alloc(actual, GCHandleType.Pinned);
					try
					{
						for (int frame = 0; frame < 20; frame++)
						{
							random.NextBytes(pcm);
							actual.AsSpan().Fill(0x5a);
							var reference = managed.Encode(pcm, pcm.Length, expected).ToArray();
							var output = IntPtr.Add(pinOutput.AddrOfPinnedObject(), 1);
							int offset = 0;
							while (offset < pcm.Length)
							{
								int fragment = Math.Min(137, pcm.Length - offset);
								int result = push(stream, IntPtr.Add(pinInput.AddrOfPinnedObject(), offset),
									(uint)fragment, out uint consumed, output, 1275, out uint size);
								Assert.AreEqual((uint)fragment, consumed);
								offset += (int)consumed;
								if (offset < pcm.Length)
								{
									Assert.AreEqual(0, result);
									Assert.AreEqual(0u, size);
								}
								else
								{
									Assert.AreEqual(1, result);
									Assert.AreEqual(reference.Length, (int)size);
									CollectionAssert.AreEqual(reference, actual.AsSpan(1, (int)size).ToArray());
								}
								Assert.AreEqual(0x5a, actual[0]);
								Assert.AreEqual(0x5a, actual[actual.Length - 1]);
							}
						}
					}
					finally { pinOutput.Free(); }
				}
				finally { pinInput.Free(); }
			}
			finally { destroy(stream); }
		}


		private sealed class PacketCapture : IAudioPassiveConsumer
		{
			public bool Active => true;
			public readonly List<byte[]> Packets = new List<byte[]>();
			public readonly List<Meta> Metadata = new List<Meta>();
			public void Write(Span<byte> data, Meta meta)
			{
				Packets.Add(data.ToArray());
				Metadata.Add(meta);
			}
		}

		// Qualify the actual current EncoderPipe boundary, not just direct
		// libopus calls. Each input fragment may complete several frames.
		// Preserve the completing Write's metadata and mid-frame bitrate change.
		[TestCase(Codec.OpusVoice, 16384, 24000)]
		[TestCase(Codec.OpusMusic, 32768, 64000)]
		public void EncoderPipeMatchesNativeAtFragmentAndBitrateBoundaries(Codec codec, int initialBitrate, int nextBitrate)
		{
			using var managed = new EncoderPipe(codec) { Bitrate = initialBitrate };
			var capture = new PacketCapture();
			managed.OutStream = capture;
			Assert.AreEqual(48000, managed.SampleRate);
			Assert.AreEqual(16, managed.BitsPerSample);
			int channels = codec == Codec.OpusVoice ? 1 : 2;
			int frameBytes = 960 * channels * 2;
			Assert.AreEqual(frameBytes, managed.PacketSize);
			var create = Export<Create>("mssv_opus_create");
			var destroy = Export<Destroy>("mssv_opus_destroy");
			var setBitrate = Export<SetBitrate>("mssv_opus_set_bitrate");
			var push = Export<Push>("mssv_opus_push");
			Assert.AreEqual(0, create((uint)channels, initialBitrate, out var stream));
			Assert.AreNotEqual(IntPtr.Zero, stream);
			try
			{
				var pcm = new byte[5 * frameBytes];
				new Random(7819).NextBytes(pcm);
				var packet = new byte[1277];
				var inputPin = GCHandle.Alloc(pcm, GCHandleType.Pinned);
				try
				{
					var outputPin = GCHandle.Alloc(packet, GCHandleType.Pinned);
					try
					{
						int offset = 0;
						int[] fragments = { 1, frameBytes - 2, frameBytes + 7, 17, 2 * frameBytes, frameBytes - 23 };
						for (int index = 0; index < fragments.Length; index++)
						{
							// Deliberately change bitrate with partial PCM buffered.
							if (index == 2)
							{
								managed.Bitrate = nextBitrate;
								Assert.AreEqual(nextBitrate, managed.Bitrate);
								Assert.AreEqual(0, setBitrate(stream, nextBitrate));
							}
							int count = fragments[index];
							int before = capture.Packets.Count;
							var meta = new Meta { Out = new MetaOut { SendMode = TargetSendMode.Voice } };
							managed.Write(pcm.AsSpan(offset, count), meta);
							int consumedTotal = 0;
							int nativePackets = 0;
							while (consumedTotal < count)
							{
								packet.AsSpan().Fill(0x5a);
								int result = push(stream, IntPtr.Add(inputPin.AddrOfPinnedObject(), offset + consumedTotal),
									(uint)(count - consumedTotal), out uint consumed,
									IntPtr.Add(outputPin.AddrOfPinnedObject(), 1), 1275, out uint size);
								Assert.That(consumed, Is.GreaterThan(0u).And.LessThanOrEqualTo((uint)(count - consumedTotal)));
								consumedTotal += (int)consumed;
								if (result == 1)
								{
									Assert.That(size, Is.GreaterThan(0u).And.LessThanOrEqualTo(1275u));
									Assert.Less(before + nativePackets, capture.Packets.Count);
									CollectionAssert.AreEqual(capture.Packets[before + nativePackets], packet.AsSpan(1, (int)size).ToArray());
									Assert.AreSame(meta, capture.Metadata[before + nativePackets]);
									Assert.AreEqual(codec, capture.Metadata[before + nativePackets].Codec);
									nativePackets++;
								}
								else
								{
									Assert.AreEqual(0, result);
									Assert.AreEqual(0u, size);
								}
								Assert.AreEqual(0x5a, packet[0]);
								Assert.AreEqual(0x5a, packet[packet.Length - 1]);
							}
							offset += count;
							Assert.AreEqual(offset / frameBytes, capture.Packets.Count);
							Assert.AreEqual(capture.Packets.Count - before, nativePackets);
						}
						Assert.AreEqual(pcm.Length, offset);
						Assert.AreEqual(5, capture.Packets.Count);
					}
					finally { outputPin.Free(); }
				}
				finally { inputPin.Free(); }
			}
			finally { destroy(stream); }
		}


		[TestCase(Codec.OpusVoice, 16384, 24000)]
		[TestCase(Codec.OpusMusic, 32768, 64000)]
		public void NativePlayerEncoderPipeMatchesManaged(Codec codec, int initialBitrate, int nextBitrate)
		{
			using var managed = new EncoderPipe(codec) { Bitrate = initialBitrate };
			using var native = NativeOpusEncoder.CreateNativePipe(codec, initialBitrate);
			Assert.AreEqual(managed.PacketSize, native.PacketSize);
			Assert.AreEqual(managed.SampleRate, native.SampleRate);
			Assert.AreEqual(managed.Channels, native.Channels);
			Assert.AreEqual(managed.BitsPerSample, native.BitsPerSample);
			Assert.AreEqual(managed.Bitrate, native.Bitrate);
			int frame = managed.PacketSize;
			var pcm = new byte[5 * frame];
			new Random(7819).NextBytes(pcm);
			// A disconnected pipe must not consume input.
			managed.Write(pcm.AsSpan(0, 7), null);
			native.Write(pcm.AsSpan(0, 7), null);
			var expected = new PacketCapture();
			var actual = new PacketCapture();
			managed.OutStream = expected;
			native.OutStream = actual;
			int offset = 0;
			foreach (int length in new[] { 1, frame - 2, frame + 7, 17, 2 * frame, frame - 23 })
			{
				if (offset == frame - 1)
				{
					managed.Bitrate = nextBitrate;
					native.Bitrate = nextBitrate;
					Assert.AreEqual(managed.Bitrate, native.Bitrate);
				}
				var meta = new Meta { Out = new MetaOut { SendMode = TargetSendMode.Voice } };
				int before = expected.Packets.Count;
				managed.Write(pcm.AsSpan(offset, length), meta);
				native.Write(pcm.AsSpan(offset, length), meta);
				offset += length;
				Assert.AreEqual(offset / frame, actual.Packets.Count);
				Assert.AreEqual(expected.Packets.Count, actual.Packets.Count);
				for (int i = before; i < actual.Packets.Count; i++)
				{
					CollectionAssert.AreEqual(expected.Packets[i], actual.Packets[i]);
					Assert.AreSame(meta, actual.Metadata[i]);
					Assert.AreEqual(codec, actual.Metadata[i].Codec);
				}
			}
			Assert.AreEqual(pcm.Length, offset);
			Assert.AreEqual(5, actual.Packets.Count);
			Assert.Throws<ArgumentOutOfRangeException>(() => native.Bitrate = 999);
			Assert.AreEqual(nextBitrate, native.Bitrate);
		}

		[Test]
		public void NativePlayerEncoderPipeDisposeIsIdempotent()
		{
			var native = NativeOpusEncoder.CreateNativePipe(Codec.OpusMusic, 32768);
			native.OutStream = new PacketCapture();
			native.Dispose();
			native.Dispose();
			Assert.Throws<ObjectDisposedException>(() => native.Write(new byte[3840], null));
			Assert.Throws<ObjectDisposedException>(() => native.Bitrate = 32000);
		}

		[Test]
		public void NativeDecoderPipeMatchesManagedAcrossSendersAndCodecSwitch()
		{
			using var managed = new DecoderPipe();
			using var native = NativeOpusDecoder.CreateNativePipe();
			var expected = new PacketCapture();
			var actual = new PacketCapture();
			managed.OutStream = expected;
			native.OutStream = actual;
			using var voiceA = OpusEncoder.Create(48000, 1, Application.Voip);
			using var voiceB = OpusEncoder.Create(48000, 1, Application.Voip);
			using var music = OpusEncoder.Create(48000, 2, Application.Audio);
			var random = new Random(7921);
			void Push(Codec codec, ushort sender, OpusEncoder encoder, bool empty = false)
			{
				var pcm = new byte[codec == Codec.OpusVoice ? 1920 : 3840];
				random.NextBytes(pcm);
				var packet = empty ? Array.Empty<byte>() : encoder.Encode(pcm, pcm.Length, new byte[1275]).ToArray();
				var meta = new Meta { Codec = codec, In = new MetaIn { Sender = new ClientId(sender), Whisper = sender == 2 } };
				managed.Write(packet, meta);
				native.Write(packet, meta);
				Assert.AreEqual(expected.Packets.Count, actual.Packets.Count);
				CollectionAssert.AreEqual(expected.Packets[expected.Packets.Count - 1], actual.Packets[actual.Packets.Count - 1]);
				Assert.AreSame(meta, actual.Metadata[actual.Metadata.Count - 1]);
				Assert.AreEqual(empty ? 0 : 3840, actual.Packets[actual.Packets.Count - 1].Length);
			}
			for (int i = 0; i < 12; i++)
			{
				Push(Codec.OpusVoice, 1, voiceA);
				Push(Codec.OpusVoice, 2, voiceB);
			}
			Push(Codec.OpusMusic, 1, music);
			Push(Codec.OpusVoice, 2, voiceB);
			Push(Codec.OpusVoice, 1, voiceA);
			Push(Codec.OpusVoice, 1, voiceA, true);
			Push(Codec.OpusMusic, 1, music, true);
			Assert.AreEqual(29, actual.Packets.Count);
		}

		[Test]
		public void NativeDecoderPipeRejectsOversizeAndRecoversWithFreshState()
		{
			using var native = NativeOpusDecoder.CreateNativePipe();
			using var managed = new DecoderPipe();
			var actual = new PacketCapture();
			var expected = new PacketCapture();
			native.OutStream = actual;
			managed.OutStream = expected;
			var meta = new Meta { Codec = Codec.OpusMusic, In = new MetaIn { Sender = new ClientId(1) } };
			Assert.Throws<ArgumentException>(() => native.Write(new byte[4097], meta));
			Assert.AreEqual(0, actual.Packets.Count);
			using var encoder = OpusEncoder.Create(48000, 2, Application.Audio);
			var pcm = new byte[3840];
			new Random(392).NextBytes(pcm);
			var packet = encoder.Encode(pcm, pcm.Length, new byte[1275]).ToArray();
			managed.Write(packet, meta);
			native.Write(packet, meta);
			Assert.AreEqual(1, actual.Packets.Count);
			CollectionAssert.AreEqual(expected.Packets[0], actual.Packets[0]);
			native.Dispose();
			native.Dispose();
			Assert.Throws<ObjectDisposedException>(() => native.Write(packet, meta));
		}

		[Test]
		public void ManagedOutputCapacityAndInputLengthAreBounded()
		{
			using var encoder = OpusEncoder.Create(48000, 2, Application.Audio);
			encoder.Bitrate = 255000;
			var pcm = new byte[3840];
			new Random(42).NextBytes(pcm);
			var output = new byte[64 + 2];
			output.AsSpan().Fill(0x5a);
			var packet = encoder.Encode(pcm, pcm.Length, output.AsSpan(1, 64));
			Assert.LessOrEqual(packet.Length, 64);
			Assert.AreEqual(0x5a, output[0]);
			Assert.AreEqual(0x5a, output[output.Length - 1]);
			Assert.Throws<ArgumentOutOfRangeException>(() => encoder.Encode(pcm, pcm.Length + 4, output));
			Assert.Throws<ArgumentOutOfRangeException>(() => encoder.Encode(pcm, 3, output));
			Assert.Throws<ArgumentException>(() => encoder.Encode(pcm, pcm.Length, Array.Empty<byte>()));
		}
	}
}
