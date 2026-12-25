// Licensed under the Open Software License v. 3.0.
using System;
using System.Net;
using TSLib.Full;
using A = TS3AudioBot.Audio.VoiceReceiveAdmission.Result;
using S = TS3AudioBot.Audio.NativeVoiceMix.Status;

namespace TS3AudioBot.Audio
{
	// One explicit consumer, one serialized receive/mix owner. The caller
	// must be the trusted connection boundary, not a mutable global epoch.
	// No worker, network subscription, recording, loopback or default attach.
	internal sealed class NativeVoiceReceiveOwner : IDisposable, IConnectionVoiceConsumer
	{
		private readonly object gate = new object();
		private readonly NativeVoiceMix mix;
		private readonly VoiceReceiveAdmission admission;
		private ulong epoch, lastNow;
		private bool active, disposed;

		internal NativeVoiceReceiveOwner(bool service, uint rate, uint burst, bool allowLegacyCleartext = false)
		{
			admission = new VoiceReceiveAdmission(rate, burst, allowLegacyCleartext);
			mix = new NativeVoiceMix(service);
		}

		// Called explicitly by a trusted application consumer on the bot scheduler.
		internal bool TryAttach(TsFullClient client, out ulong value) => client.TryAttachVoiceConsumer(this, out value);

		bool IConnectionVoiceConsumer.Begin(ulong value, IPEndPoint peer, ulong nowMs) => Begin(value, peer, nowMs);
		void IConnectionVoiceConsumer.Receive(ulong value, IPEndPoint source, bool authenticated, bool whisper,
			uint generation, ushort wireId, ReadOnlySpan<byte> payload, ulong nowMs)
			=> Push(value, source, authenticated, whisper, generation, wireId, payload, nowMs, out _);
		void IConnectionVoiceConsumer.SenderLeft(ulong value, ushort sender) => RemoveSender(value, sender);
		void IConnectionVoiceConsumer.Close(ulong value) => Close(value);

		private bool Current(ulong value) => !disposed && active && value == epoch;

		internal bool Begin(ulong value, IPEndPoint peer, ulong now)
		{
			lock (gate)
			{
				if (disposed || active || !admission.Begin(value, peer, now)) return false;
				epoch = value;
				lastNow = now;
				try
				{
					if (mix.Begin(value) != S.Ok) { Dispose(); return false; }
					active = true;
					return true;
				}
				catch { Dispose(); throw; }
			}
		}

		// Admission must be a deliberate trusted sender-visibility/consent
		// decision; unknown voice never allocates a native decoder.
		internal bool AddSender(ulong value, ushort sender, ulong now)
		{
			lock (gate)
			{
				if (!Current(value) || now < lastNow) return false;
				lastNow = now;
				return admission.AddSender(value, sender, now);
			}
		}

		internal A Push(ulong value, IPEndPoint peer, bool authenticated, bool whisper,
			uint generation, ushort wireId, ReadOnlySpan<byte> payload, ulong now, out S native)
		{
			lock (gate)
			{
				native = S.Stale;
				if (!Current(value)) return A.Stale;
				if (now < lastNow) { native = S.Invalid; return A.Invalid; }
				lastNow = now;
				A result = admission.Admit(value, peer, authenticated, whisper, generation, wireId, payload, now);
				if (result != A.Accepted)
				{
					native = S.Invalid;
					return result;
				}
				try
				{
					// Exactly one call. Partial, overflow and codec error are
					// terminal for the input; never replay consumed audio.
					native = mix.Push(value, whisper, payload, now);
					if (native == S.Stale) Dispose();
					return result;
				}
				catch { Dispose(); throw; }
			}
		}

		internal bool RemoveSender(ulong value, ushort sender)
		{
			lock (gate)
			{
				if (!Current(value) || !admission.RemoveSender(value, sender)) return false;
				try
				{
					S result = mix.Remove(value, sender);
					if (result == S.Ok || result == S.Absent) return true;
					Dispose();
					return false;
				}
				catch { Dispose(); throw; }
			}
		}

		// Idle expiry releases native decoder/PCM only. A still explicitly
		// admitted visible sender may start a fresh decoder on a later packet.
		internal S Expire(ulong value, ulong now, ulong idle, out int removed)
		{
			lock (gate)
			{
				removed = 0;
				if (!Current(value)) return S.Stale;
				if (now < lastNow || idle == 0) return S.Invalid;
				lastNow = now;
				try { return mix.Expire(value, now, idle, out removed); }
				catch { Dispose(); throw; }
			}
		}

		internal S Pull(ulong value, Span<byte> pcm, out int written)
		{
			lock (gate)
			{
				written = 0;
				if (!Current(value)) return S.Stale;
				try { return mix.Pull(value, pcm, out written); }
				catch { Dispose(); throw; }
			}
		}

		internal S Count(ulong value, out int count)
		{
			lock (gate)
			{
				count = 0;
				if (!Current(value)) return S.Stale;
				try { return mix.Count(value, out count); }
				catch { Dispose(); throw; }
			}
		}

		internal bool Close(ulong value)
		{
			lock (gate)
			{
				if (!Current(value)) return false;
				// Revoke admission before retiring the native buffers.
				admission.Close(value);
				active = false;
				try
				{
					if (mix.Close(value) == S.Ok) return true;
					Dispose();
					return false;
				}
				catch { Dispose(); throw; }
			}
		}

		public void Dispose()
		{
			lock (gate)
			{
				if (disposed) return;
				disposed = true;
				admission.Close(epoch);
				active = false;
				mix.Dispose();
			}
		}
	}
}
