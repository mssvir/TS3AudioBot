// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Buffers.Binary;
using System.Runtime.InteropServices;
using TS3AudioBot.Audio;
using TSLib;
using TSLib.Audio.Opus;
using S = TS3AudioBot.Audio.NativeVoiceMix.Status;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class NativeVoiceMixTests
	{
		[SetUp]
		public void RequirePinnedImage()
		{
			if (Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_VOICE_MIX") != "1")
				Assert.Ignore("Explicit native receive integration required");
			Assert.IsTrue(RuntimeInformation.IsOSPlatform(OSPlatform.Linux));
			Assert.IsNotEmpty(Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_LIBRARY"));
			Assert.IsNotEmpty(Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SHA256"));
		}

		private static byte[] Packet(ushort sender, Codec codec)
		{
			int channels = codec == Codec.OpusVoice ? 1 : 2;
			using var encoder = OpusEncoder.Create(48000, channels,
				channels == 1 ? Application.Voip : Application.Audio);
			encoder.Bitrate = 32000;
			byte[] pcm = new byte[960 * channels * 2];
			new Random(257).NextBytes(pcm);
			var encoded = encoder.Encode(pcm, pcm.Length, new byte[1275]).ToArray();
			var packet = new byte[5 + encoded.Length];
			BinaryPrimitives.WriteUInt16BigEndian(packet.AsSpan(2), sender);
			packet[4] = (byte)codec;
			encoded.CopyTo(packet, 5);
			return packet;
		}

		[Test]
		public void EpochRetirementAndDispose()
		{
			using var mix = new NativeVoiceMix(false);
			Assert.AreEqual(S.Invalid, mix.Begin(0));
			Assert.AreEqual(S.Ok, mix.Begin(5));
			Assert.AreEqual(S.Stale, mix.Begin(6));
			byte[] packet = Packet(7, Codec.OpusVoice);
			Assert.AreEqual(S.Stale, mix.Push(4, false, packet, 1));
			Assert.AreEqual(S.Queued, mix.Push(5, false, packet, 1));
			Assert.AreEqual(S.Ok, mix.Count(5, out int count));
			Assert.AreEqual(1, count);
			Assert.AreEqual(S.Stale, mix.Close(4));
			Assert.AreEqual(S.Ok, mix.Close(5));
			Assert.AreEqual(S.Stale, mix.Begin(5));
			Assert.AreEqual(S.Ok, mix.Begin(6));
			Assert.AreEqual(S.Ok, mix.Pull(6, new byte[3840], out int written));
			Assert.AreEqual(0, written);
			Assert.AreEqual(S.Stale, mix.Push(5, false, packet, 2));
			mix.Dispose();
			Assert.AreEqual(S.Stale, mix.Begin(7));
			Assert.AreEqual(S.Stale, mix.Count(6, out count));
			Assert.AreEqual(0, count);
		}

		[TestCase(Codec.OpusVoice, false)]
		[TestCase(Codec.OpusMusic, true)]
		public void DecodedStereoAndCanaries(Codec codec, bool whisper)
		{
			using var mix = new NativeVoiceMix(false);
			Assert.AreEqual(S.Ok, mix.Begin(1));
			byte[] packet = Packet(4, codec);
			int channels = codec == Codec.OpusVoice ? 1 : 2;
			using var decoder = OpusDecoder.Create(48000, channels);
			var expected = decoder.Decode(packet.AsSpan(5), new byte[960 * channels * 2]).ToArray();
			Assert.AreEqual(960 * channels * 2, expected.Length);
			Assert.AreEqual(S.Queued, mix.Push(1, whisper, packet, 100));
			var output = new byte[3842];
			output.AsSpan().Fill(0x5a);
			Assert.AreEqual(S.Invalid, mix.Pull(1, output.AsSpan(1, 3839), out int written));
			Assert.AreEqual(0, written);
			Assert.AreEqual(S.Ok, mix.Pull(1, output.AsSpan(1, 3840), out written));
			Assert.AreEqual(3840, written);
			Assert.AreEqual(0x5a, output[0]);
			Assert.AreEqual(0x5a, output[3841]);
			if (channels == 2)
				CollectionAssert.AreEqual(expected, output.AsSpan(1, written).ToArray());
			else
				for (int i = 0; i < 960; ++i)
				{
					Assert.AreEqual(expected[i*2], output[1+i*4]);
					Assert.AreEqual(expected[i*2+1], output[2+i*4]);
					Assert.AreEqual(expected[i*2], output[3+i*4]);
					Assert.AreEqual(expected[i*2+1], output[4+i*4]);
				}
		}

		[Test]
		public void CapacityDepartureAndExpiry()
		{
			using var mix = new NativeVoiceMix(false);
			Assert.AreEqual(S.Ok, mix.Begin(1));
			var packet = Packet(1, Codec.OpusMusic);
			for (ushort sender = 1; sender <= 8; ++sender)
			{
				BinaryPrimitives.WriteUInt16BigEndian(packet.AsSpan(2), sender);
				Assert.AreEqual(S.Queued, mix.Push(1, false, packet, 100));
			}
			BinaryPrimitives.WriteUInt16BigEndian(packet.AsSpan(2), 9);
			Assert.AreEqual(S.Capacity, mix.Push(1, false, packet, 100));
			Assert.AreEqual(S.Ok, mix.Remove(1, 3));
			Assert.AreEqual(S.Absent, mix.Remove(1, 3));
			Assert.AreEqual(S.Queued, mix.Push(1, false, packet, 101));
			Assert.AreEqual(S.Ok, mix.Expire(1, 110, 10, out int removed));
			Assert.AreEqual(7, removed);
			Assert.AreEqual(S.Ok, mix.Count(1, out int count));
			Assert.AreEqual(1, count);
			Assert.AreEqual(S.Ok, mix.Expire(1, 111, 10, out removed));
			Assert.AreEqual(1, removed);
		}

		[Test]
		public void PartialAndOverflowAreExplicitAndNotRetried()
		{
			using var mix = new NativeVoiceMix(false);
			Assert.AreEqual(S.Ok, mix.Begin(1));
			var packet = Packet(1, Codec.OpusMusic);
			for (ulong i = 0; i < 8; ++i)
				Assert.AreEqual(S.Queued, mix.Push(1, false, packet, i));
			Assert.AreEqual(S.Partial, mix.Push(1, false, packet, 8));
			Assert.AreEqual(S.Overflow, mix.Push(1, false, packet, 9));
			Assert.AreEqual(S.Ok, mix.Pull(1, new byte[32768], out int written));
			Assert.AreEqual(32768, written);
			Assert.AreEqual(S.Ok, mix.Pull(1, new byte[3840], out written));
			Assert.AreEqual(0, written);
			Assert.AreEqual(S.Queued, mix.Push(1, false, packet, 10));
		}
	}
}
