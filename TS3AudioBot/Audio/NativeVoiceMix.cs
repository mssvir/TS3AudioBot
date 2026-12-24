// Licensed under the Open Software License v. 3.0.
using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace TS3AudioBot.Audio
{
	// An explicit receive owner only. No registration, recording, loopback,
	// callback, automatic retry or thread is created by this adapter.
	internal sealed class NativeVoiceMix : IDisposable
	{
		internal enum Status : int
		{
			Ok = 0, Queued = 1, Partial = 2, Absent = 3,
			Invalid = -1, Stale = -2, Unsupported = -3, Capacity = -4,
			CodecError = -5, Overflow = -6, AllocationFailed = -7
		}

		internal const int SenderCapacity = 8;
		internal const int ReadCapacity = 32768;
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint Version();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate Status Create(out IntPtr value);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate void Destroy(IntPtr value);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate Status EpochCall(IntPtr value, ulong epoch);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate Status PushCall(IntPtr value, ulong epoch, uint whisper, ref byte packet, uint size, ulong now);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate Status PullCall(IntPtr value, ulong epoch, ref byte pcm, uint capacity, out uint written);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate Status RemoveCall(IntPtr value, ulong epoch, uint sender);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate Status ExpireCall(IntPtr value, ulong epoch, ulong now, ulong idle, out uint removed);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate Status CountCall(IntPtr value, ulong epoch, out uint count);

		private sealed class Exports
		{
			internal readonly Create Create;
			internal readonly Destroy Destroy;
			internal readonly EpochCall Begin, Close;
			internal readonly PushCall Push;
			internal readonly PullCall Pull;
			internal readonly RemoveCall Remove;
			internal readonly ExpireCall Expire;
			internal readonly CountCall Count;

			internal Exports(bool service)
			{
				if (!BitConverter.IsLittleEndian)
					throw new PlatformNotSupportedException("Native voice mix requires little-endian PCM");
				IntPtr image = NativeSessionLibrary.GetReceiveHandle(service);
				T Get<T>(string name) where T : Delegate =>
					Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(image, "mssv_voice_mix_" + name));
				if (Get<Version>("abi_version")() != 1)
					throw new InvalidOperationException("Native voice mix ABI mismatch");
				Create = Get<Create>("create");
				Destroy = Get<Destroy>("destroy");
				Begin = Get<EpochCall>("begin");
				Close = Get<EpochCall>("close");
				Push = Get<PushCall>("push");
				Pull = Get<PullCall>("pull");
				Remove = Get<RemoveCall>("remove");
				Expire = Get<ExpireCall>("expire");
				Count = Get<CountCall>("count");
			}
		}

		private sealed class MixHandle : SafeHandleZeroOrMinusOneIsInvalid
		{
			private readonly Destroy destroy;
			internal MixHandle(IntPtr value, Destroy destroy) : base(true)
			{
				this.destroy = destroy;
				SetHandle(value);
			}
			protected override bool ReleaseHandle() { destroy(handle); return true; }
		}

		private static readonly Lazy<Exports> Validation = new Lazy<Exports>(() => new Exports(false));
		private static readonly Lazy<Exports> Service = new Lazy<Exports>(() => new Exports(true));
		private readonly object gate = new object();
		private readonly Exports api;
		private readonly MixHandle owner;
		private ulong epoch;
		private bool active;

		internal NativeVoiceMix(bool service)
		{
			api = (service ? Service : Validation).Value;
			var result = api.Create(out var value);
			if (result != Status.Ok || value == IntPtr.Zero || value == new IntPtr(-1))
			{
				if (value != IntPtr.Zero && value != new IntPtr(-1)) api.Destroy(value);
				throw new InvalidOperationException("Native voice mix creation failed: " + result);
			}
			try { owner = new MixHandle(value, api.Destroy); }
			catch { api.Destroy(value); throw; }
		}

		// All calls, including destruction, serialize on this one owner only.
		// The handle never escapes; the field keeps it rooted throughout a call.
		private bool Current(ulong value) => !owner.IsClosed && active && value == epoch;
		internal Status Begin(ulong value)
		{
			lock (gate)
			{
				if (owner.IsClosed) return Status.Stale;
				if (value == 0) return Status.Invalid;
				if (active || value <= epoch) return Status.Stale;
				var result = api.Begin(owner.DangerousGetHandle(), value);
				if (result == Status.Ok) { epoch = value; active = true; }
				return result;
			}
		}

		internal Status Close(ulong value)
		{
			lock (gate)
			{
				if (!Current(value)) return Status.Stale;
				var result = api.Close(owner.DangerousGetHandle(), value);
				active = false;
				// Fail closed if native state cannot be retired.
				if (result != Status.Ok) owner.Dispose();
				return result;
			}
		}

		// S2C payload includes the five-byte voice header. The transport owner
		// must already have admitted endpoint, sender, sequence and rate.
		// Partial, overflow and codec error are terminal for this input.
		internal Status Push(ulong value, bool whisper, ReadOnlySpan<byte> packet, ulong nowMs)
		{
			lock (gate)
			{
				if (!Current(value)) return Status.Stale;
				if (packet.Length < 6 || packet.Length > 4096) return Status.Invalid;
				return api.Push(owner.DangerousGetHandle(), value, whisper ? 1u : 0u,
					ref MemoryMarshal.GetReference(packet), (uint)packet.Length, nowMs);
			}
		}

		internal Status Pull(ulong value, Span<byte> pcm, out int written)
		{
			lock (gate)
			{
				written = 0;
				if (!Current(value)) return Status.Stale;
				if (pcm.Length > ReadCapacity || pcm.Length % 4 != 0) return Status.Invalid;
				if (pcm.IsEmpty) return Status.Ok;
				var result = api.Pull(owner.DangerousGetHandle(), value,
					ref MemoryMarshal.GetReference(pcm), (uint)pcm.Length, out uint size);
				if (size > pcm.Length || size % 4 != 0 || (result != Status.Ok && size != 0))
				{
					active = false;
					owner.Dispose();
					throw new InvalidOperationException("Invalid native voice mix PCM result");
				}
				written = (int)size;
				return result;
			}
		}

		internal Status Remove(ulong value, ushort sender)
		{
			lock (gate)
			{
				if (!Current(value)) return Status.Stale;
				return sender == 0 ? Status.Invalid : api.Remove(owner.DangerousGetHandle(), value, sender);
			}
		}

		internal Status Expire(ulong value, ulong nowMs, ulong idleMs, out int removed)
		{
			lock (gate)
			{
				removed = 0;
				if (!Current(value)) return Status.Stale;
				if (idleMs == 0) return Status.Invalid;
				var result = api.Expire(owner.DangerousGetHandle(), value, nowMs, idleMs, out uint count);
				removed = CheckCount(result, count);
				return result;
			}
		}

		internal Status Count(ulong value, out int count)
		{
			lock (gate)
			{
				count = 0;
				if (!Current(value)) return Status.Stale;
				var result = api.Count(owner.DangerousGetHandle(), value, out uint size);
				count = CheckCount(result, size);
				return result;
			}
		}

		private int CheckCount(Status status, uint count)
		{
			if (count > SenderCapacity || (status != Status.Ok && count != 0))
			{
				active = false;
				owner.Dispose();
				throw new InvalidOperationException("Invalid native voice mix sender count");
			}
			return (int)count;
		}

		public void Dispose()
		{
			lock (gate)
			{
				if (owner.IsClosed) return;
				try { if (active) api.Close(owner.DangerousGetHandle(), epoch); }
				finally { active = false; owner.Dispose(); }
			}
		}
	}
}
