// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Collections.Generic;
using TSLib;
using TSLib.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class DecoderPipeFactoryTests
	{
		private sealed class Decoder : IOpusPcmDecoder
		{
			public readonly Codec Codec;
			public int Calls;
			public int Disposals;
			public int? OverrideLength;
			public bool ThrowOnDecode;
			public Decoder(Codec codec) { Codec = codec; }

			public int Decode(ReadOnlySpan<byte> packet, Span<byte> pcm)
			{
				Assert.AreEqual(0, Disposals);
				Calls++;
				if (ThrowOnDecode) throw new InvalidOperationException("Synthetic decoder failure");
				if (OverrideLength.HasValue) return OverrideLength.Value;
				if (packet.IsEmpty) return 0;
				pcm.Slice(0, 4).Fill((byte)Calls);
				return 4;
			}

			public void Dispose() { Disposals++; }
		}

		private sealed class Capture : IAudioPassiveConsumer
		{
			public bool Active => true;
			public readonly List<byte[]> Frames = new List<byte[]>();
			public readonly List<Meta> Metadata = new List<Meta>();
			public void Write(Span<byte> data, Meta meta)
			{
				Frames.Add(data.ToArray());
				Metadata.Add(meta);
			}
		}

		private static Meta Input(ushort sender, Codec codec) =>
			new Meta { Codec = codec, In = new MetaIn { Sender = new ClientId(sender) } };

		private static DecoderPipe Create(List<Decoder> opened) =>
			new DecoderPipe(codec =>
			{
				var decoder = new Decoder(codec);
				opened.Add(decoder);
				return decoder;
			});

		[Test]
		public void FactoryIsLazyAndCodecSwitchReleasesOnlyTheAffectedSender()
		{
			var opened = new List<Decoder>();
			using var pipe = Create(opened);
			var a = Input(1, Codec.OpusVoice);
			var b = Input(2, Codec.OpusVoice);
			var music = Input(1, Codec.OpusMusic);
			var packet = new byte[] { 1 };
			pipe.Write(packet, a);
			Assert.IsEmpty(opened);
			var capture = new Capture();
			pipe.OutStream = capture;
			pipe.Write(packet, null);
			Assert.IsEmpty(opened);
			pipe.Write(packet, a);
			pipe.Write(packet, b);
			pipe.Write(packet, a);
			Assert.AreEqual(2, opened.Count);
			Assert.AreEqual(2, opened[0].Calls);
			Assert.AreEqual(1, opened[1].Calls);
			pipe.Write(packet, music);
			Assert.AreEqual(3, opened.Count);
			Assert.AreEqual(Codec.OpusMusic, opened[2].Codec);
			Assert.AreEqual(1, opened[0].Disposals);
			Assert.AreEqual(0, opened[1].Disposals);
			pipe.Write(packet, b);
			Assert.AreEqual(2, opened[1].Calls);
			Assert.AreSame(b, capture.Metadata[4]);
			CollectionAssert.AreEqual(new byte[] { 2, 2, 2, 2 }, capture.Frames[4]);
			pipe.Dispose();
			pipe.Dispose();
			foreach (var decoder in opened) Assert.AreEqual(1, decoder.Disposals);
			Assert.Throws<ObjectDisposedException>(() => pipe.Write(packet, a));
		}

		[TestCase(-1)]
		[TestCase(0)]
		[TestCase(3)]
		[TestCase(8196)]
		public void InvalidPcmLengthDoesNotReachConsumerAndDiscardsOnlyFailingState(int length)
		{
			var opened = new List<Decoder>();
			using var pipe = Create(opened);
			var capture = new Capture();
			pipe.OutStream = capture;
			var a = Input(1, Codec.OpusMusic);
			var b = Input(2, Codec.OpusMusic);
			var packet = new byte[] { 1 };
			pipe.Write(packet, a);
			pipe.Write(packet, b);
			opened[0].OverrideLength = length;
			Assert.Throws<InvalidOperationException>(() => pipe.Write(packet, a));
			Assert.AreEqual(2, capture.Frames.Count);
			Assert.AreEqual(1, opened[0].Disposals);
			Assert.AreEqual(0, opened[1].Disposals);
			pipe.Write(packet, b);
			pipe.Write(packet, a);
			Assert.AreEqual(3, opened.Count);
			Assert.AreEqual(2, opened[1].Calls);
			Assert.AreEqual(1, opened[2].Calls);
			CollectionAssert.AreEqual(new byte[] { 1, 1, 1, 1 }, capture.Frames[3]);
			Assert.AreSame(a, capture.Metadata[3]);
		}

		[Test]
		public void EmptyPacketAndDecoderExceptionPreserveTheConsumerBoundary()
		{
			var opened = new List<Decoder>();
			using var pipe = Create(opened);
			var capture = new Capture();
			pipe.OutStream = capture;
			var a = Input(1, Codec.OpusVoice);
			var empty = Array.Empty<byte>();
			var packet = new byte[] { 1 };
			pipe.Write(empty, a);
			Assert.AreEqual(1, capture.Frames.Count);
			Assert.IsEmpty(capture.Frames[0]);
			Assert.AreSame(a, capture.Metadata[0]);
			opened[0].OverrideLength = 4;
			Assert.Throws<InvalidOperationException>(() => pipe.Write(empty, a));
			Assert.AreEqual(1, capture.Frames.Count);
			Assert.AreEqual(1, opened[0].Disposals);
			pipe.Write(packet, a);
			opened[1].ThrowOnDecode = true;
			Assert.Throws<InvalidOperationException>(() => pipe.Write(packet, a));
			Assert.AreEqual(2, capture.Frames.Count);
			Assert.AreEqual(1, opened[1].Disposals);
			pipe.Write(packet, a);
			Assert.AreEqual(3, opened.Count);
			Assert.AreEqual(3, capture.Frames.Count);
			Assert.AreEqual(1, opened[2].Calls);
		}
	}
}
