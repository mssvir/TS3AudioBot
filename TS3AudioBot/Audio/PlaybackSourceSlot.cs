// Licensed under the Open Software License v. 3.0.
using System;
using System.Threading;

namespace TS3AudioBot.Audio
{
	// Immutable snapshots at the managed/native process ownership boundary.
	// A pending generation may publish once. Stale reads, retirements and
	// delayed starts cannot mutate a replacement. No per-read allocation.
	internal sealed class PlaybackSourceSlot<T> where T : class
	{
		internal sealed class State
		{
			internal readonly object Generation;
			internal readonly T? Value;
			internal State(object generation, T? value) { Generation = generation; Value = value; }
		}
		private State state = new State(new object(), null);
		internal State Current => Volatile.Read(ref state);
		internal bool IsCurrent(State expected) => ReferenceEquals(Current, expected);

		internal State? Begin(State? expected, out T? retired)
		{
			var next = new State(new object(), null);
			while (true)
			{
				var previous = Current;
				if (expected != null && !ReferenceEquals(expected, previous))
				{
					retired = null;
					return null;
				}
				if (ReferenceEquals(Interlocked.CompareExchange(ref state, next, previous), previous))
				{
					retired = previous.Value;
					return next;
				}
			}
		}

		internal bool Publish(State pending, T value)
		{
			if (pending.Value != null || value == null) return false;
			return ReferenceEquals(Interlocked.CompareExchange(ref state,
				new State(pending.Generation, value), pending), pending);
		}

		internal bool Retire(State active)
		{
			if (active.Value == null) return false;
			return ReferenceEquals(Interlocked.CompareExchange(ref state,
				new State(active.Generation, null), active), active);
		}
	}
}
