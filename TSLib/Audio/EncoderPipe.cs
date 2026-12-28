// TSLib - A free TeamSpeak 3 and 5 client library
// Copyright (C) 2017  TSLib contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the Open Software License v. 3.0
//
// You should have received a copy of the Open Software License along with this
// program. If not, see <https://opensource.org/licenses/OSL-3.0>.

using System;
using TSLib.Audio.Opus;

namespace TSLib.Audio
{
	/// <summary>Owned, serially used Opus stream; returns zero until a packet is ready.</summary>
	public interface IOpusPacketStream : IDisposable
	{
		int Bitrate { get; set; }
		int Push(ReadOnlySpan<byte> input, Span<byte> output, out int consumed);
	}

	public class EncoderPipe : IAudioPipe, IDisposable, ISampleInfo
	{
		public bool Active => OutStream?.Active ?? false;
		public IAudioPassiveConsumer? OutStream { get; set; }

		public Codec Codec { get; }
		public int SampleRate { get; }
		public int Channels { get; }
		public int BitsPerSample { get; }

		public int PacketSize { get; }
		public int Bitrate
		{
			get => nativeStream != null ? nativeStream.Bitrate : opusEncoder!.Bitrate;
			set { if (nativeStream != null) nativeStream.Bitrate = value; else opusEncoder!.Bitrate = value; }
		}

		// opus
		private readonly OpusEncoder? opusEncoder;
		private readonly IOpusPacketStream? nativeStream;
		private const int NativeInputLimit = 1024 * 1024;

		private const int SegmentFrames = 960;
		// todo add upper limit to buffer size and drop everying over
		private byte[] notEncodedBuffer = Array.Empty<byte>();
		private int notEncodedLength;
		// https://tools.ietf.org/html/rfc6716#section-3.2.1
		private const int max_encoded_size = 255 * 4 + 255;
		private readonly byte[] encodedBuffer = new byte[max_encoded_size];

		public EncoderPipe(Codec codec)
		{
			Codec = codec;

			switch (codec)
			{
			case Codec.Raw:
				throw new InvalidOperationException("Raw is not a valid encoding target");
			case Codec.SpeexNarrowband:
				throw new NotSupportedException();
			case Codec.SpeexWideband:
				throw new NotSupportedException();
			case Codec.SpeexUltraWideband:
				throw new NotSupportedException();
			case Codec.CeltMono:
				throw new NotSupportedException();

			case Codec.OpusVoice:
				SampleRate = 48000;
				Channels = 1;
				opusEncoder = OpusEncoder.Create(SampleRate, Channels, Application.Voip);
				Bitrate = 8192 * 2;
				break;

			case Codec.OpusMusic:
				SampleRate = 48000;
				Channels = 2;
				opusEncoder = OpusEncoder.Create(SampleRate, Channels, Application.Audio);
				Bitrate = 8192 * 4;
				break;

			default:
				throw new ArgumentOutOfRangeException(nameof(codec));
			}

			BitsPerSample = 16;
			PacketSize = opusEncoder.FrameByteCount(SegmentFrames);
		}

		/// <summary>Transfers ownership of the supplied 48 kHz, LE16 packet stream.</summary>
		public EncoderPipe(Codec codec, IOpusPacketStream stream)
		{
			if (codec != Codec.OpusVoice && codec != Codec.OpusMusic)
				throw new ArgumentOutOfRangeException(nameof(codec));
			nativeStream = stream ?? throw new ArgumentNullException(nameof(stream));
			Codec = codec;
			SampleRate = 48000;
			Channels = codec == Codec.OpusVoice ? 1 : 2;
			BitsPerSample = 16;
			PacketSize = SegmentFrames * Channels * sizeof(short);
		}

		public void Write(Span<byte> data, Meta? meta)
		{
			if (OutStream is null)
				return;

			if (nativeStream != null)
			{
				while (!data.IsEmpty)
				{
					var input = data.Slice(0, Math.Min(data.Length, NativeInputLimit));
					int size = nativeStream.Push(input, encodedBuffer, out int consumed);
					if (consumed <= 0 || consumed > input.Length || size < 0 || size > encodedBuffer.Length)
						throw new InvalidOperationException("Invalid Opus packet stream result");
					data = data.Slice(consumed);
					if (size != 0)
					{
						meta ??= new Meta();
						meta.Codec = Codec;
						OutStream?.Write(encodedBuffer.AsSpan(0, size), meta);
					}
				}
				return;
			}

			int newSoundBufferLength = data.Length + notEncodedLength;
			if (newSoundBufferLength > notEncodedBuffer.Length)
			{
				var tmpSoundBuffer = new byte[newSoundBufferLength];
				Array.Copy(notEncodedBuffer, 0, tmpSoundBuffer, 0, notEncodedLength);
				notEncodedBuffer = tmpSoundBuffer;
			}

			var soundBuffer = notEncodedBuffer.AsSpan();
			data.CopyTo(soundBuffer.Slice(notEncodedLength));

			int segmentCount = newSoundBufferLength / PacketSize;
			int segmentsEnd = segmentCount * PacketSize;
			notEncodedLength = newSoundBufferLength - segmentsEnd;

			for (int i = 0; i < segmentCount; i++)
			{
				var encodedData = opusEncoder!.Encode(soundBuffer.Slice(i * PacketSize, PacketSize), PacketSize, encodedBuffer);
				meta ??= new Meta();
				meta.Codec = Codec; // TODO copy ?
				OutStream?.Write(encodedData, meta);
			}

			soundBuffer.Slice(segmentsEnd, notEncodedLength).CopyTo(soundBuffer);
		}

		public TimeSpan GetPlayLength(int bytes)
		{
			return TimeSpan.FromSeconds(bytes / (double)(SampleRate * (BitsPerSample / 8) * Channels));
		}

		public void Dispose()
		{
			nativeStream?.Dispose();
			opusEncoder?.Dispose();
		}
	}
}
