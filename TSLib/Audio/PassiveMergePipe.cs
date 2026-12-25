// TSLib - A free TeamSpeak 3 and 5 client library
// Copyright (C) 2017  TSLib contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the Open Software License v. 3.0
//
// You should have received a copy of the Open Software License along with this
// program. If not, see <https://opensource.org/licenses/OSL-3.0>.

using System;
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;

namespace TSLib.Audio
{
	// Serialized, synchronous arithmetic boundary. No producer ownership or
	// buffering is transferred. Only the complete sample prefix is passed.
	public interface IPcmMergeBackend
	{
		void Accumulate(ReadOnlySpan<short> pcm, Span<int> sum);
		void Finish(ReadOnlySpan<int> sum, Span<short> pcm);
	}

	public class PassiveMergePipe : IAudioPassiveProducer, ICollection<IAudioPassiveProducer>
	{
		private IAudioPassiveProducer[] safeProducerList = Array.Empty<IAudioPassiveProducer>();
		private readonly List<IAudioPassiveProducer> producerList = new List<IAudioPassiveProducer>();
		private readonly object listLock = new object();
		private volatile bool changed;
		private readonly int[] accBuffer = new int[4096];
		private readonly IPcmMergeBackend? backend;

		public PassiveMergePipe() { }
		public PassiveMergePipe(IPcmMergeBackend backend)
		{
			this.backend = backend ?? throw new ArgumentNullException(nameof(backend));
		}

		public int Count { get { lock (listLock) return producerList.Count; } }
		public bool IsReadOnly => false;

		public void Add(IAudioPassiveProducer addProducer)
		{
			lock (listLock)
			{
				if (addProducer != this && !producerList.Contains(addProducer))
				{
					producerList.Add(addProducer);
					changed = true;
				}
			}
		}

		public bool Remove(IAudioPassiveProducer removeProducer)
		{
			lock (listLock)
			{
				var removed = producerList.Remove(removeProducer);
				changed |= removed;
				return removed;
			}
		}

		public void Clear()
		{
			lock (listLock)
			{
				producerList.Clear();
				changed = true;
			}
		}

		public int Read(byte[] buffer, int offset, int length, out Meta? meta)
		{
			if (changed)
			{
				lock (listLock)
				{
					if (changed)
					{
						safeProducerList = producerList.ToArray();
						changed = false;
					}
				}
			}

			meta = null;

			if (safeProducerList.Length == 0)
				return 0;

			if (safeProducerList.Length == 1)
				return safeProducerList[0].Read(buffer, offset, length, out meta);

			int maxReadLength = Math.Min(accBuffer.Length, length);
			Array.Clear(accBuffer, 0, maxReadLength);

			var pcmBuffer = MemoryMarshal.Cast<byte, short>(buffer);
			int read = 0;

			foreach (var producer in safeProducerList)
			{
				int ppread = producer.Read(buffer, offset, maxReadLength, out meta);
				if (ppread == 0)
					continue;

				read = Math.Max(read, ppread);
				// The legacy nonzero-offset behavior is intentionally unchanged.
				if (backend != null && offset == 0 && ppread >= 2 && ppread <= maxReadLength)
					backend.Accumulate(pcmBuffer.Slice(0, ppread / 2), accBuffer.AsSpan(0, ppread / 2));
				else
					for (int i = 0; i < ppread / 2; i++)
						accBuffer[i] += pcmBuffer[i];
			}

			if (backend != null && offset == 0 && read >= 2 && read <= maxReadLength)
				backend.Finish(accBuffer.AsSpan(0, read / 2), pcmBuffer.Slice(0, read / 2));
			else
				for (int i = 0; i < read / 2; i++)
					pcmBuffer[i] = (short)Math.Max(Math.Min(accBuffer[i], short.MaxValue), short.MinValue);

			return read;
		}

		// Collection operations describe registered membership, not the
		// audio reader's last published snapshot. Dispose retires only owned
		// registrations, including sources never read by the audio thread.
		private IAudioPassiveProducer[] RegisteredSnapshot()
		{
			lock (listLock) return producerList.ToArray();
		}

		IEnumerator<IAudioPassiveProducer> IEnumerable<IAudioPassiveProducer>.GetEnumerator()
			=> ((IEnumerable<IAudioPassiveProducer>)RegisteredSnapshot()).GetEnumerator();

		IEnumerator IEnumerable.GetEnumerator() => RegisteredSnapshot().GetEnumerator();

		public bool Contains(IAudioPassiveProducer item) { lock (listLock) return producerList.Contains(item); }

		public void CopyTo(IAudioPassiveProducer[] array, int arrayIndex)
		{
			lock (listLock) producerList.CopyTo(array, arrayIndex);
		}

		public void Dispose()
		{
			IAudioPassiveProducer[] list;
			lock (listLock)
			{
				list = producerList.ToArray();
				producerList.Clear();
				changed = true;
			}
			foreach (var producer in list)
				producer.Dispose();
		}
	}
}
