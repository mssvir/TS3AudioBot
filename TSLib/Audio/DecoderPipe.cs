// TSLib - A free TeamSpeak 3 and 5 client library
// Copyright (C) 2017  TSLib contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the Open Software License v. 3.0
//
// You should have received a copy of the Open Software License along with this
// program. If not, see <https://opensource.org/licenses/OSL-3.0>.

using System;
using System.Collections.Generic;
using TSLib.Audio.Opus;

namespace TSLib.Audio
{
	/// <summary>Owned, serially used decoder producing 48 kHz stereo LE16 PCM.</summary>
	public interface IOpusPcmDecoder : IDisposable
	{
		int Decode(ReadOnlySpan<byte> packet, Span<byte> stereoPcm);
	}

	public class DecoderPipe : IAudioPipe, IDisposable, ISampleInfo
	{
		public bool Active => OutStream?.Active ?? false;
		public IAudioPassiveConsumer? OutStream { get; set; }

		public int SampleRate { get; } = 48_000;
		public int Channels { get; } = 2;
		public int BitsPerSample { get; } = 16;

		// TOOO:
		// - Add some sort of decoder reuse to reduce concurrent amount of decoders (see ctl 'reset')
		// - Clean up decoders after some time (Control: Tick?)
		// - Make dispose threadsafe OR redefine thread safety requirements for pipes.

		private readonly Dictionary<ClientId, (OpusDecoder, Codec)> decoders = new Dictionary<ClientId, (OpusDecoder, Codec)>();
		private readonly byte[] decodedBuffer;
		private readonly Func<Codec, IOpusPcmDecoder>? nativeFactory;
		private readonly Dictionary<ClientId, (IOpusPcmDecoder Decoder, Codec Codec)> nativeDecoders
			= new Dictionary<ClientId, (IOpusPcmDecoder, Codec)>();
		private bool nativeDisposed;

		public DecoderPipe()
		{
			decodedBuffer = new byte[4096 * 2];
		}

		/// <summary>Opt-in decoder factory; the pipe owns each returned decoder.
		/// Write and Dispose must be serialized, as with the managed pipe.</summary>
		public DecoderPipe(Func<Codec, IOpusPcmDecoder> factory) : this()
		{
			nativeFactory = factory ?? throw new ArgumentNullException(nameof(factory));
		}

		public void Write(Span<byte> data, Meta? meta)
		{
			if (nativeFactory != null)
			{
				WriteNative(data, meta);
				return;
			}
			if (OutStream is null || meta?.Codec is null)
				return;

			switch (meta.Codec.Value)
			{
			case Codec.OpusVoice:
				{
					var decoder = GetDecoder(meta.In.Sender, Codec.OpusVoice);
					var decodedData = decoder.Decode(data, decodedBuffer.AsSpan(0, decodedBuffer.Length / 2));
					int dataLength = decodedData.Length;
					if (!AudioTools.TryMonoToStereo(decodedBuffer, ref dataLength))
						break;
					OutStream?.Write(decodedBuffer.AsSpan(0, dataLength), meta);
				}
				break;

			case Codec.OpusMusic:
				{
					var decoder = GetDecoder(meta.In.Sender, Codec.OpusMusic);
					var decodedData = decoder.Decode(data, decodedBuffer);
					OutStream?.Write(decodedData, meta);
				}
				break;

			default:
				// Cannot decode
				break;
			}
		}

		private void WriteNative(Span<byte> data, Meta? meta)
		{
			if (nativeDisposed) throw new ObjectDisposedException(nameof(DecoderPipe));
			if (OutStream is null || meta?.Codec is null) return;
			var codec = meta.Codec.Value;
			if (codec != Codec.OpusVoice && codec != Codec.OpusMusic) return;
			var sender = meta.In.Sender;
			if (!nativeDecoders.TryGetValue(sender, out var entry) || entry.Codec != codec)
			{
				if (entry.Decoder != null)
				{
					nativeDecoders.Remove(sender);
					entry.Decoder.Dispose();
				}
				var decoder = nativeFactory!(codec) ?? throw new InvalidOperationException("Decoder factory returned null");
				try { nativeDecoders.Add(sender, (decoder, codec)); }
				catch { decoder.Dispose(); throw; }
				entry = (decoder, codec);
			}
			int length;
			try
			{
				length = entry.Decoder.Decode(data, decodedBuffer);
				if (length < 0 || length > decodedBuffer.Length || length % 4 != 0 ||
					(!data.IsEmpty && length == 0) || (data.IsEmpty && length != 0))
					throw new InvalidOperationException("Invalid native decoder PCM result");
			}
			catch
			{
				// The native codec may be poisoned. Never reuse that state or
				// retry the same packet after an unknown amount of codec progress.
				nativeDecoders.Remove(sender);
				entry.Decoder.Dispose();
				throw;
			}
			OutStream?.Write(decodedBuffer.AsSpan(0, length), meta);
		}

		private OpusDecoder GetDecoder(ClientId sender, Codec codec)
		{
			if (decoders.TryGetValue(sender, out var decoder))
			{
				if (decoder.Item2 == codec)
					return decoder.Item1;
				else
					decoder.Item1.Dispose();
			}

			var newDecoder = CreateDecoder(codec);
			decoders[sender] = (newDecoder, codec);
			return newDecoder;
		}

		private OpusDecoder CreateDecoder(Codec codec)
		{
			return codec switch
			{
				Codec.OpusVoice => OpusDecoder.Create(SampleRate, 1),
				Codec.OpusMusic => OpusDecoder.Create(SampleRate, 2),
				_ => throw new NotSupportedException(),
			};
		}

		public void Dispose()
		{
			if (nativeFactory != null)
			{
				if (nativeDisposed) return;
				nativeDisposed = true;
				foreach (var entry in nativeDecoders.Values) entry.Decoder.Dispose();
				nativeDecoders.Clear();
				return;
			}
			foreach (var (decoder, _) in decoders.Values)
			{
				decoder.Dispose();
			}
		}
	}
}
