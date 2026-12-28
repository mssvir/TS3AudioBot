// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using TSLib;
using TSLib.Full;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class VoiceTransportBoundaryTests
	{
		private const string PrivateText = "MAoDAgbAAgEgAgEB";
		private static readonly byte[] Payload = { 0, 0, 0, 1, 4, 0 };

		private static TsCrypt Crypto(bool initialize)
		{
			var identity = TsCrypt.LoadIdentity(PrivateText, 0);
			Assert.IsTrue(identity.Ok);
			var crypt = new TsCrypt(identity.Value);
			if (initialize)
			{
				var alpha = Convert.ToBase64String(new byte[10]);
				var beta = Convert.ToBase64String(new byte[10]);
				Assert.IsTrue(crypt.CryptoInit(alpha, beta, identity.Value.PublicKeyString).Ok);
			}
			return crypt;
		}

		[TestCase(false, false)]
		[TestCase(true, true)]
		[TestCase(true, false)]
		public void ActualDecryptDistinguishesSessionEaxFromDummyAndCleartext(bool initialized, bool encrypted)
		{
			var crypt = Crypto(initialized);
			var sent = new Packet<S2C>(Payload, PacketType.Voice, 12, 0);
			sent.UnencryptedFlag = initialized && !encrypted;
			crypt.Encrypt(ref sent);
			var received = Packet<S2C>.FromRaw(sent.Raw).Value;
			Assert.IsTrue(crypt.Decrypt(ref received, out bool authenticated));
			Assert.AreEqual(initialized && encrypted, authenticated);
			CollectionAssert.AreEqual(Payload, received.Data);
		}

		[Test]
		public void TamperedSessionTagNeverReportsAuthentication()
		{
			var crypt = Crypto(true);
			var sent = new Packet<S2C>(Payload, PacketType.VoiceWhisper, 12, 0);
			crypt.Encrypt(ref sent);
			sent.Raw[0] ^= 0x80;
			var received = Packet<S2C>.FromRaw(sent.Raw).Value;
			Assert.IsFalse(crypt.Decrypt(ref received, out bool authenticated));
			Assert.IsFalse(authenticated);
		}

		[Test]
		public void ActualVoiceWindowAdvancesAcrossWireWrap()
		{
			var window = new GenerationWindow(65536);
			window.Advance(65530);
			Assert.AreEqual(0u, window.GetGeneration(65533));
			Assert.IsTrue(PacketHandler<S2C,C2S>.TryAdvanceVoiceWindow(window, 65533));
			Assert.AreEqual(1u, window.GetGeneration(2));
			Assert.IsTrue(PacketHandler<S2C,C2S>.TryAdvanceVoiceWindow(window, 2));
			Assert.AreEqual(1u, window.Generation);
			Assert.AreEqual(3, window.MappedBaseOffset);
			Assert.IsFalse(PacketHandler<S2C,C2S>.TryAdvanceVoiceWindow(window, 2));
			Assert.AreEqual(1u, window.GetGeneration(3));
			Assert.IsTrue(PacketHandler<S2C,C2S>.TryAdvanceVoiceWindow(window, 3));
		}
	}
}
