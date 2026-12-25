// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Buffers.Binary;
using System.Net;
using TS3AudioBot.Audio;
using TSLib;
using TSLib.Audio.Opus;
using TSLib.Full;
using A = TS3AudioBot.Audio.VoiceReceiveAdmission.Result;
using S = TS3AudioBot.Audio.NativeVoiceMix.Status;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class NativeVoiceReceiveOwnerTests
	{
		private static IPEndPoint Peer() => new IPEndPoint(IPAddress.Loopback, 12401);

		[SetUp]
		public void RequirePinnedImage()
		{
			if (Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_VOICE_MIX") != "1")
				Assert.Ignore("Explicit native receive integration required");
			Assert.IsNotEmpty(Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_LIBRARY"));
			Assert.IsNotEmpty(Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SHA256"));
		}

		private static byte[] Packet(ushort sender)
		{
			using var encoder = OpusEncoder.Create(48000, 2, Application.Audio);
			encoder.Bitrate = 32000;
			byte[] pcm = new byte[3840];
			new Random(211).NextBytes(pcm);
			var encoded = encoder.Encode(pcm, pcm.Length, new byte[1275]).ToArray();
			var result = new byte[5 + encoded.Length];
			BinaryPrimitives.WriteUInt16BigEndian(result.AsSpan(2), sender);
			result[4] = (byte)Codec.OpusMusic;
			encoded.CopyTo(result, 5);
			return result;
		}

		[Test]
		public void RejectedPacketsNeverAllocateAndDepartureRetiresPcm()
		{
			using var owner = new NativeVoiceReceiveOwner(false, 50, 4);
			var packet = Packet(7);
			Assert.IsTrue(owner.Begin(1, Peer(), 0));
			Assert.AreEqual(A.UnknownSender, owner.Push(1, Peer(), true, false, 0, 1, packet, 0, out _));
			Assert.AreEqual(S.Ok, owner.Count(1, out int count));
			Assert.AreEqual(0, count);
			Assert.IsTrue(owner.AddSender(1, 7, 0));
			Assert.AreEqual(A.Unauthenticated, owner.Push(1, Peer(), false, false, 0, 2, packet, 0, out _));
			Assert.AreEqual(A.Endpoint, owner.Push(1, new IPEndPoint(IPAddress.Loopback, 12402), true, false, 0, 2, packet, 0, out _));
			Assert.AreEqual(A.Accepted, owner.Push(1, Peer(), true, false, 0, 2, packet, 0, out S native));
			Assert.AreEqual(S.Queued, native);
			Assert.AreEqual(S.Ok, owner.Count(1, out count));
			Assert.AreEqual(1, count);
			Assert.IsTrue(owner.RemoveSender(1, 7));
			Assert.AreEqual(S.Ok, owner.Pull(1, new byte[3840], out int written));
			Assert.AreEqual(0, written);
			Assert.AreEqual(A.UnknownSender, owner.Push(1, Peer(), true, false, 0, 3, packet, 0, out _));
		}

		[Test]
		public void ClosedEpochCannotWriteOrDrainReplacement()
		{
			using var owner = new NativeVoiceReceiveOwner(false, 50, 4);
			var packet = Packet(1);
			Assert.IsTrue(owner.Begin(1, Peer(), 0));
			Assert.IsTrue(owner.AddSender(1, 1, 0));
			Assert.AreEqual(A.Accepted, owner.Push(1, Peer(), true, false, 0, 1, packet, 0, out _));
			Assert.IsTrue(owner.Close(1));
			Assert.IsTrue(owner.Begin(2, Peer(), 0));
			Assert.IsFalse(owner.Close(1));
			Assert.IsFalse(owner.AddSender(1, 1, 0));
			Assert.AreEqual(A.Stale, owner.Push(1, Peer(), true, false, 0, 2, packet, 0, out _));
			Assert.AreEqual(S.Stale, owner.Pull(1, new byte[3840], out int written));
			Assert.AreEqual(0, written);
			Assert.AreEqual(S.Ok, owner.Pull(2, new byte[3840], out written));
			Assert.AreEqual(0, written);
			Assert.IsTrue(owner.AddSender(2, 1, 0));
			Assert.AreEqual(A.Accepted, owner.Push(2, Peer(), true, false, 0, 1, packet, 0, out S native));
			Assert.AreEqual(S.Queued, native);
			owner.Dispose();
			Assert.AreEqual(A.Stale, owner.Push(2, Peer(), true, false, 0, 2, packet, 0, out _));
		}

		[Test]
		public void ConnectionBindingUsesCapturedEpochAndRevokesOnDepartureAndClose()
		{
			using var owner = new NativeVoiceReceiveOwner(false, 50, 4);
			var first = new ConnectionVoiceBinding(1, Peer());
			Assert.IsTrue(first.TryAttach(owner, 0));
			Assert.IsTrue(owner.AddSender(1, 7, 0));
			var packet = Packet(7);
			first.Receive(Peer(), false, false, 0, 1, packet, 0);
			Assert.AreEqual(S.Ok, owner.Count(1, out int count));
			Assert.AreEqual(0, count);
			first.Receive(Peer(), true, false, 0, 1, packet, 0);
			Assert.AreEqual(S.Ok, owner.Count(1, out count));
			Assert.AreEqual(1, count);
			first.SenderLeft(7);
			Assert.AreEqual(S.Ok, owner.Count(1, out count));
			Assert.AreEqual(0, count);
			first.Close();
			Assert.IsFalse(first.TryAttach(owner, 0));
			var second = new ConnectionVoiceBinding(2, Peer());
			Assert.IsTrue(second.TryAttach(owner, 0));
			Assert.IsTrue(owner.AddSender(2, 7, 0));
			first.Receive(Peer(), true, false, 0, 2, packet, 0);
			first.SenderLeft(7);
			first.Close();
			Assert.AreEqual(S.Ok, owner.Count(2, out count));
			Assert.AreEqual(0, count);
			second.Receive(Peer(), true, false, 0, 1, packet, 0);
			Assert.AreEqual(S.Ok, owner.Count(2, out count));
			Assert.AreEqual(1, count);
			second.Close();
			Assert.AreEqual(S.Stale, owner.Count(2, out count));
		}

		[Test]
		public void OverflowCannotBeReplayedAndIdleExpiryReleasesDecoder()
		{
			using var owner = new NativeVoiceReceiveOwner(false, 100, 12);
			var packet = Packet(1);
			Assert.IsTrue(owner.Begin(1, Peer(), 0));
			Assert.IsTrue(owner.AddSender(1, 1, 0));
			for (ushort id = 1; id <= 10; ++id)
			{
				Assert.AreEqual(A.Accepted, owner.Push(1, Peer(), true, false, 0, id, packet, 0, out S native));
				Assert.AreEqual(id <= 8 ? S.Queued : id == 9 ? S.Partial : S.Overflow, native);
			}
			Assert.AreEqual(S.Ok, owner.Pull(1, new byte[32768], out int written));
			Assert.AreEqual(32768, written);
			Assert.AreEqual(A.Replay, owner.Push(1, Peer(), true, false, 0, 10, packet, 1, out _));
			Assert.AreEqual(S.Ok, owner.Expire(1, 10, 10, out int removed));
			Assert.AreEqual(1, removed);
			Assert.AreEqual(S.Ok, owner.Count(1, out int count));
			Assert.AreEqual(0, count);
			Assert.AreEqual(A.Accepted, owner.Push(1, Peer(), true, false, 0, 11, packet, 10, out S next));
			Assert.AreEqual(S.Queued, next);
		}
	}
}
