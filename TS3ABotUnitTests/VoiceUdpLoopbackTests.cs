// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Threading;
using TSLib;
using TSLib.Full;
using TSLib.Helper;

namespace TS3ABotUnitTests
{
	// Exercise the real asynchronous PacketHandler socket, endpoint check,
	// decryption and voice callbacks with synthetic data only. This is not
	// a full TeamSpeak server handshake or an actual customer connection.
	[TestFixture]
	public sealed class VoiceUdpLoopbackTests
	{
		private const string PrivateText = "MAoDAgbAAgEgAgEB";
		private static readonly byte[] Payload = { 0, 0, 0, 1, 4, 0 };

		private static TsCrypt Crypto()
		{
			var identity = TsCrypt.LoadIdentity(PrivateText, 0);
			Assert.IsTrue(identity.Ok);
			var crypt = new TsCrypt(identity.Value);
			var alpha = Convert.ToBase64String(new byte[10]);
			var beta = Convert.ToBase64String(new byte[10]);
			Assert.IsTrue(crypt.CryptoInit(alpha, beta, identity.Value.PublicKeyString).Ok);
			return crypt;
		}

		private static Socket Peer()
		{
			var socket = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
			try
			{
				socket.Bind(new IPEndPoint(IPAddress.Loopback, 0));
				socket.ReceiveTimeout = 3000;
				socket.SendTimeout = 3000;
				return socket;
			}
			catch { socket.Dispose(); throw; }
		}

		private static byte[] Wire(TsCrypt crypt, ushort id, bool clear = false,
			bool tamper = false, PacketType type = PacketType.Voice)
		{
			var packet = new Packet<S2C>(Payload, type, id, 0) { UnencryptedFlag = clear };
			crypt.Encrypt(ref packet);
			if (tamper) packet.Raw[0] ^= 0x80;
			return packet.Raw;
		}

		[Test]
		public void WrongEndpointCannotAdvanceWindowAndAuthenticPeerStillDelivers()
		{
			using var peer = Peer();
			using var other = Peer();
			// Socket.LocalEndPoint may expose a cached mutable endpoint.
			// Mutate only a separate caller-owned copy; retain the true port.
			var bound = (IPEndPoint)peer.LocalEndPoint;
			var truePeer = new IPEndPoint(bound.Address, bound.Port);
			var expected = new IPEndPoint(bound.Address, bound.Port);
			Assert.AreNotEqual(expected.Port, ((IPEndPoint)other.LocalEndPoint).Port);
			var senderCrypto = Crypto();
			var handler = new PacketHandler<S2C, C2S>(Crypto(), Id.Null);
			var received = new ConcurrentQueue<(IPEndPoint Source, bool Auth, ushort Id, uint Generation, PacketType Type, byte[] Payload)>();
			var legacy = new ConcurrentQueue<ushort>();
			handler.VoicePacketEvent = (IPEndPoint source, bool auth, ref Packet<S2C> packet) =>
				received.Enqueue((new IPEndPoint(source.Address, source.Port), auth, packet.PacketId,
					packet.GenerationId, packet.PacketType, (byte[])packet.Data.Clone()));
			handler.PacketEvent = (ref Packet<S2C> packet) =>
			{
				if (packet.PacketType == PacketType.Voice || packet.PacketType == PacketType.VoiceWhisper)
					legacy.Enqueue(packet.PacketId);
			};
			try
			{
				// PacketHandler emits its real Init1 datagram to the ephemeral
				// peer. It reveals the ephemeral client port without reflection.
				Assert.IsTrue(handler.Connect(expected).Ok);
				EndPoint client = new IPEndPoint(IPAddress.Any, 0);
				var buffer = new byte[4096];
				int count = peer.ReceiveFrom(buffer, ref client);
				Assert.Greater(count, TsCrypt.MacLen + C2S.HeaderLen);
				Assert.IsTrue(IPAddress.IsLoopback(((IPEndPoint)client).Address));

				// Mutating the caller's endpoint must not alter transport trust.
				expected.Port = ((IPEndPoint)other.LocalEndPoint).Port;
				other.SendTo(Wire(senderCrypto, 20), client);
				Assert.IsFalse(SpinWait.SpinUntil(() => !received.IsEmpty || !legacy.IsEmpty, 250),
					"An otherwise authentic datagram from the wrong UDP source was delivered.");

				peer.SendTo(Wire(senderCrypto, 1), client);
				Assert.IsTrue(SpinWait.SpinUntil(() => received.Count >= 1 && legacy.Count >= 1, 3000));
				peer.SendTo(Wire(senderCrypto, 2, clear: true), client);
				Assert.IsTrue(SpinWait.SpinUntil(() => received.Count >= 2 && legacy.Count >= 2, 3000));
				peer.SendTo(Wire(senderCrypto, 3, tamper: true), client);
				peer.SendTo(Wire(senderCrypto, 2, clear: true), client);
				peer.SendTo(Wire(senderCrypto, 4, type: PacketType.VoiceWhisper), client);
				Assert.IsTrue(SpinWait.SpinUntil(() => received.Count >= 3 && legacy.Count >= 3, 3000));
				// Final same-peer voice acts as a receive-loop barrier.
				peer.SendTo(Wire(senderCrypto, 5), client);
				Assert.IsTrue(SpinWait.SpinUntil(() => received.Count >= 4 && legacy.Count >= 4, 3000));

				var events = received.ToArray();
				CollectionAssert.AreEqual(new ushort[] { 1, 2, 4, 5 }, legacy.ToArray());
				Assert.AreEqual(4, events.Length);
				CollectionAssert.AreEqual(new ushort[] { 1, 2, 4, 5 },
					Array.ConvertAll(events, e => e.Id));
				CollectionAssert.AreEqual(new[] { true, false, true, true },
					Array.ConvertAll(events, e => e.Auth));
				Assert.AreEqual(PacketType.VoiceWhisper, events[2].Type);
				foreach (var e in events)
				{
					Assert.AreEqual(truePeer, e.Source);
					Assert.AreEqual(0u, e.Generation);
					CollectionAssert.AreEqual(Payload, e.Payload);
				}
			}
			finally { handler.Stop(); }
		}
	}
}
