// Licensed under the Open Software License v. 3.0.
using System;
using System.Net;
using NLog;

namespace TSLib.Full
{
	// Explicit in-process trust boundary, not a public plugin subscription.
	// Implementations serialize their own lifecycle and reject stale epochs.
	// Receive is synchronous, must not retain payload or call the scheduler.
	internal interface IConnectionVoiceConsumer
	{
		bool Begin(ulong epoch, IPEndPoint peer, ulong nowMs);
		void Receive(ulong epoch, IPEndPoint source, bool authenticated, bool whisper,
			uint generation, ushort wireId, ReadOnlySpan<byte> payload, ulong nowMs);
		void SenderLeft(ulong epoch, ushort sender);
		void Close(ulong epoch);
	}

	// Captured by the real ConnectionContext. A binding is single-use:
	// disconnect or explicit revoke cannot be undone on that connection.
	internal sealed class ConnectionVoiceBinding
	{
		private static readonly Logger Log = LogManager.GetLogger("TSLib.ConnectionVoiceBinding");
		private readonly object gate = new object();
		private readonly ulong epoch;
		private readonly IPEndPoint peer;
		private bool used, closed;
		private IConnectionVoiceConsumer? consumer;

		internal ConnectionVoiceBinding(ulong epoch, IPEndPoint peer)
		{
			if (epoch == 0) throw new ArgumentOutOfRangeException(nameof(epoch));
			this.epoch = epoch;
			var address = peer.Address;
			this.peer = new IPEndPoint(address.AddressFamily == System.Net.Sockets.AddressFamily.InterNetworkV6
				? new IPAddress(address.GetAddressBytes(), address.ScopeId)
				: new IPAddress(address.GetAddressBytes()), peer.Port);
		}

		internal bool TryAttach(IConnectionVoiceConsumer candidate, ulong nowMs)
		{
			if (candidate == null) throw new ArgumentNullException(nameof(candidate));
			lock (gate)
			{
				if (closed || used) return false;
				used = true;
			}
			// No consumer code runs under the transport state lock.
			// Begin failure does not close an owner belonging to another binding.
			if (!candidate.Begin(epoch, new IPEndPoint(peer.Address, peer.Port), nowMs)) return false;
			lock (gate)
			{
				if (!closed)
				{
					consumer = candidate;
					return true;
				}
			}
			// Revocation raced with Begin; never publish this consumer.
			CloseConsumer(candidate);
			return false;
		}

		private IConnectionVoiceConsumer? Snapshot()
		{
			lock (gate) return closed ? null : consumer;
		}

		internal void Receive(IPEndPoint source, bool authenticated, bool whisper,
			uint generation, ushort wireId, ReadOnlySpan<byte> payload, ulong nowMs)
		{
			if (source == null || !peer.Equals(source)) return;
			var target = Snapshot();
			if (target == null) return;
			try { target.Receive(epoch, source, authenticated, whisper, generation, wireId, payload, nowMs); }
			catch (Exception ex)
			{
				Log.Warn(ex, "Explicit voice consumer failed; revoking connection binding");
				Close();
			}
		}

		internal void SenderLeft(ushort sender)
		{
			var target = Snapshot();
			if (target == null) return;
			try { target.SenderLeft(epoch, sender); }
			catch (Exception ex)
			{
				Log.Warn(ex, "Explicit voice sender retirement failed; revoking connection binding");
				Close();
			}
		}

		internal void Close()
		{
			IConnectionVoiceConsumer? target;
			lock (gate)
			{
				closed = true;
				target = consumer;
				consumer = null;
			}
			if (target != null) CloseConsumer(target);
		}

		private void CloseConsumer(IConnectionVoiceConsumer target)
		{
			try { target.Close(epoch); }
			catch (Exception ex) { Log.Warn(ex, "Explicit voice consumer close failed"); }
		}
	}
}
