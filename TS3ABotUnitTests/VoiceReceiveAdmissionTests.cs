// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Net;
using TS3AudioBot.Audio;
using R = TS3AudioBot.Audio.VoiceReceiveAdmission.Result;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class VoiceReceiveAdmissionTests
	{
		private static IPEndPoint Peer() => new IPEndPoint(IPAddress.Loopback, 12345);
		private static byte[] Packet(ushort sender = 1, byte codec = 4) =>
			new byte[] { 0, 0, (byte)(sender >> 8), (byte)sender, codec, 0 };

		[Test]
		public void EndpointSnapshotAuthenticationAndEpoch()
		{
			var p = new VoiceReceiveAdmission(50, 2);
			var endpoint = Peer();
			Assert.IsFalse(p.Begin(0, endpoint, 0));
			Assert.IsTrue(p.Begin(1, endpoint, 10));
			Assert.IsTrue(p.AddSender(1, 1, 10));
			endpoint.Port++;
			Assert.AreEqual(R.Endpoint, p.Admit(1, endpoint, true, false, 0, 1, Packet(), 11));
			Assert.AreEqual(R.Unauthenticated, p.Admit(1, Peer(), false, false, 0, 1, Packet(), 11));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, false, 0, 1, Packet(), 11));
			Assert.IsFalse(p.Close(2));
			Assert.IsTrue(p.Close(1));
			Assert.AreEqual(R.Stale, p.Admit(1, Peer(), true, false, 0, 2, Packet(), 12));
			Assert.IsFalse(p.Begin(1, Peer(), 0));
			Assert.IsTrue(p.Begin(2, Peer(), 0));
			Assert.AreEqual(R.UnknownSender, p.Admit(2, Peer(), true, false, 0, 1, Packet(), 0));
		}

		[Test]
		public void IndependentLanesWrapAndNoReplays()
		{
			var p = new VoiceReceiveAdmission(50, 10);
			Assert.IsTrue(p.Begin(1, Peer(), 0));
			Assert.IsTrue(p.AddSender(1, 1, 0));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, false, 0, 65535, Packet(), 0));
			Assert.AreEqual(R.Replay, p.Admit(1, Peer(), true, false, 0, 0, Packet(), 0));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, false, 1, 0, Packet(), 0));
			Assert.AreEqual(R.Replay, p.Admit(1, Peer(), true, false, 1, 0, Packet(), 0));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, true, 0, 0, Packet(), 0));
			Assert.AreEqual(R.Replay, p.Admit(1, Peer(), true, true, 0, 0, Packet(), 0));
		}

		[Test]
		public void SenderCapacityDepartureAndNoAutomaticAdmission()
		{
			var p = new VoiceReceiveAdmission(50, 2);
			Assert.IsTrue(p.Begin(1, Peer(), 0));
			for (ushort id = 1; id <= 8; ++id) Assert.IsTrue(p.AddSender(1, id, 0));
			Assert.IsFalse(p.AddSender(1, 9, 0));
			Assert.AreEqual(R.UnknownSender, p.Admit(1, Peer(), true, false, 0, 1, Packet(9), 0));
			Assert.IsFalse(p.RemoveSender(2, 1));
			Assert.IsTrue(p.RemoveSender(1, 1));
			Assert.IsTrue(p.AddSender(1, 9, 0));
			Assert.AreEqual(R.Replay, p.Admit(1, Peer(), true, false, 0, 1, Packet(9), 0));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, false, 0, 2, Packet(9), 0));
			Assert.AreEqual(R.UnknownSender, p.Admit(1, Peer(), true, false, 0, 3, Packet(1), 0));
		}

		[Test]
		public void RateCreditIsSharedAcrossLanesAndCannotBeResetByNotification()
		{
			var p = new VoiceReceiveAdmission(50, 2);
			Assert.IsTrue(p.Begin(1, Peer(), 100));
			Assert.IsTrue(p.AddSender(1, 1, 100));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, false, 0, 1, Packet(), 100));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, true, 0, 1, Packet(), 100));
			Assert.IsTrue(p.AddSender(1, 1, 100));
			Assert.AreEqual(R.RateLimited, p.Admit(1, Peer(), true, false, 0, 2, Packet(), 119));
			Assert.AreEqual(R.Replay, p.Admit(1, Peer(), true, false, 0, 2, Packet(), 120));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, false, 0, 3, Packet(), 120));
			Assert.AreEqual(R.Invalid, p.Admit(1, Peer(), true, false, 0, 4, Packet(), 119));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, false, 0, 4, Packet(), ulong.MaxValue));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, false, 0, 5, Packet(), ulong.MaxValue));
			Assert.AreEqual(R.RateLimited, p.Admit(1, Peer(), true, false, 0, 6, Packet(), ulong.MaxValue));
		}

		[Test]
		public void ExplicitLegacyPolicyAndInvalidPayload()
		{
			var p = new VoiceReceiveAdmission(50, 2, allowLegacyCleartext: true);
			Assert.IsTrue(p.Begin(1, Peer(), 0));
			Assert.IsTrue(p.AddSender(1, 1, 0));
			Assert.AreEqual(R.Invalid, p.Admit(1, Peer(), false, false, 0, 1, new byte[5], 0));
			Assert.AreEqual(R.Invalid, p.Admit(1, Peer(), false, false, 0, 2, new byte[4086], 0));
			Assert.AreEqual(R.Unsupported, p.Admit(1, Peer(), false, false, 0, 3, Packet(1, 127), 0));
			Assert.AreEqual(R.Invalid, p.Admit(1, Peer(), false, false, 0, 4, Packet(0), 0));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), false, false, 0, 5, Packet(), 0));
			Assert.AreEqual(R.Accepted, p.Admit(1, Peer(), true, false, 0, 5, Packet(), 0));
			Assert.AreEqual(R.Replay, p.Admit(1, Peer(), true, false, 0, 5, Packet(), 0));
			Assert.AreEqual(R.Replay, p.Admit(1, Peer(), false, false, 0, 5, Packet(), 0));
		}
	}
}
