// Licensed under the Open Software License v. 3.0.
using System;
using System.Buffers.Binary;
using System.Net;

namespace TS3AudioBot.Audio
{
	// Pure admission policy for an explicitly owned receive path.
	// Not a socket or cryptographic verifier. Only the trusted transport
	// may supply packet authentication, source endpoint and generation.
	// The owner must serialize all calls AND subsequent native mix operations
	// under the same gate. No PCM, callbacks or automatic sender admission.
	internal sealed class VoiceReceiveAdmission
	{
		internal enum Result
		{
			Accepted, Stale, Endpoint, Unauthenticated, Replay, Invalid,
			Unsupported, UnknownSender, RateLimited
		}

		internal const int MaxPayload = 4096 - 8 - 3;
		private readonly Slot[] slots = new Slot[NativeVoiceMix.SenderCapacity];
		private readonly uint rate;
		private readonly ulong capacity;
		private readonly bool allowLegacyCleartext;
		private IPEndPoint? endpoint;
		private ulong epoch, lastNow;
		private bool active;
		private Lane voice, whisper, legacyVoice, legacyWhisper;

		private struct Lane { internal bool Seen; internal ulong Last; }
		private struct Slot
		{
			internal ushort Sender;
			internal ulong Credit, Last;
		}

		// Rate in packets/second; burst in packets. Integer milli-packet
		// arithmetic avoids floating-point drift and overflow.
		internal VoiceReceiveAdmission(uint rate, uint burst, bool allowLegacyCleartext = false)
		{
			if (rate == 0 || rate > 1000) throw new ArgumentOutOfRangeException(nameof(rate));
			if (burst == 0 || burst > 1000) throw new ArgumentOutOfRangeException(nameof(burst));
			this.rate = rate;
			capacity = 1000UL * burst;
			this.allowLegacyCleartext = allowLegacyCleartext;
		}

		internal bool Begin(ulong value, IPEndPoint peer, ulong now)
		{
			if (active || value == 0 || value <= epoch || peer == null || peer.Port == 0) return false;
			var address = peer.Address;
			// Snapshot mutable endpoint and IPv6 scope instead of retaining a
			// caller-controlled object.
			var copy = address.AddressFamily == System.Net.Sockets.AddressFamily.InterNetworkV6
				? new IPAddress(address.GetAddressBytes(), address.ScopeId)
				: new IPAddress(address.GetAddressBytes());
			endpoint = new IPEndPoint(copy, peer.Port);
			Array.Clear(slots, 0, slots.Length);
			voice = default; whisper = default;
			legacyVoice = default; legacyWhisper = default;
			epoch = value; lastNow = now; active = true;
			return true;
		}

		private bool Current(ulong value) => active && value == epoch;
		internal bool Close(ulong value)
		{
			if (!Current(value)) return false;
			active = false; endpoint = null;
			Array.Clear(slots, 0, slots.Length);
			voice = default; whisper = default;
			legacyVoice = default; legacyWhisper = default;
			return true;
		}

		// Called ONLY after a trusted sender visibility/admission event.
		// Repeated notifications do not reset rate credit. Departure must
		// also retire the sender's decoder and PCM in the owning mixer.
		internal bool AddSender(ulong value, ushort sender, ulong now)
		{
			if (!Current(value) || sender == 0 || now < lastNow) return false;
			lastNow = now;
			int free = -1;
			for (int i = 0; i < slots.Length; ++i)
			{
				if (slots[i].Sender == sender) return true;
				if (slots[i].Sender == 0 && free < 0) free = i;
			}
			if (free < 0) return false;
			slots[free] = new Slot { Sender = sender, Credit = capacity, Last = now };
			return true;
		}

		internal bool RemoveSender(ulong value, ushort sender)
		{
			if (!Current(value) || sender == 0) return false;
			for (int i = 0; i < slots.Length; ++i)
				if (slots[i].Sender == sender) { slots[i] = default; return true; }
			return false;
		}

		// Strict increasing OUTER packet sequence, separately for voice and
		// whisper. No reordering, no inferred generation or implicit downgrade.
		// Legacy cleartext, if deliberately enabled, is endpoint/sequence
		// filtered only: it is NOT authenticated and cannot establish trust.
		internal Result Admit(ulong value, IPEndPoint source, bool authenticated,
			bool isWhisper, uint generation, ushort wireId, ReadOnlySpan<byte> payload, ulong now)
		{
			if (!Current(value)) return Result.Stale;
			if (source == null || !endpoint!.Equals(source)) return Result.Endpoint;
			if (!authenticated && !allowLegacyCleartext) return Result.Unauthenticated;
			if (now < lastNow) return Result.Invalid;
			lastNow = now;
			// Cleartext cannot advance authenticated replay state. The rate
			// budget is shared, so the optional legacy profile remains a
			// compatibility tradeoff, not a cryptographic trust boundary.
			ref Lane lane = ref (authenticated
				? ref (isWhisper ? ref whisper : ref voice)
				: ref (isWhisper ? ref legacyWhisper : ref legacyVoice));
			ulong seq = ((ulong)generation << 16) | wireId;
			if (lane.Seen && seq <= lane.Last) return Result.Replay;
			// Consume accepted transport sequence even if payload is dropped.
			// Retrying dropped audio must not become possible after a refill.
			lane.Seen = true; lane.Last = seq;
			if (payload.Length < 6 || payload.Length > MaxPayload) return Result.Invalid;
			ushort sender = BinaryPrimitives.ReadUInt16BigEndian(payload.Slice(2, 2));
			if (sender == 0) return Result.Invalid;
			if (payload[4] != 4 && payload[4] != 5) return Result.Unsupported;
			for (int i = 0; i < slots.Length; ++i)
			{
				ref Slot slot = ref slots[i];
				if (slot.Sender != sender) continue;
				ulong elapsed = now - slot.Last;
				// Saturate before multiplying, even for ulong.MaxValue.
				ulong missing = capacity - slot.Credit;
				ulong refillTime = (missing + rate - 1) / rate;
				slot.Credit += elapsed >= refillTime ? missing : elapsed * rate;
				slot.Last = now;
				if (slot.Credit < 1000) return Result.RateLimited;
				slot.Credit -= 1000;
				return Result.Accepted;
			}
			return Result.UnknownSender;
		}
	}
}
