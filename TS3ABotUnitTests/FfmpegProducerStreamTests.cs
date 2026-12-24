using NUnit.Framework;
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Linq;
using System.Threading;
using TS3AudioBot.Audio;
using TS3AudioBot.Config;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class FfmpegProducerStreamTests
	{
		[Test]
		public void ReadRespectsDestinationOffset()
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			producer.AudioStart("synthetic").GetAwaiter().GetResult();
			var buffer = new byte[] { 9, 9, 9, 9, 9, 9 };
			Assert.AreEqual(2, producer.Read(buffer, 2, 2, out _));
			CollectionAssert.AreEqual(new byte[] { 9, 9, 1, 2, 9, 9 }, buffer);
		}

		[Test]
		[Timeout(5000)]
		public void IcyReaderStartsOnlyAfterProcessAndDisposesOnce()
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			using var input = new MemoryStream(new byte[] { 10, 20, 30, 40, 0 });
			var result = producer.StartIcyStream("synthetic", input, 4);
			Assert.IsTrue(result.Ok);
			Assert.IsTrue(process.Closed.Wait(TimeSpan.FromSeconds(2)), "ICY reader did not finish");
			CollectionAssert.AreEqual(new byte[] { 10, 20, 30, 40 }, process.Written.ToArray());
			producer.AudioStop();
			Assert.AreEqual(1, process.DisposeCalls);
		}

		[Test]
		public void InvalidIcyIntervalDoesNotStartProcess()
		{
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => throw new AssertionException("Must not start process"));
			var input = new MemoryStream();
			var result = producer.StartIcyStream("synthetic", input, 0);
			Assert.IsFalse(result.Ok);
			Assert.IsFalse(input.CanRead);
		}

		[Test]
		[Timeout(5000)]
		public void FragmentedIcyMetadataDoesNotOverwriteEarlierBytes()
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			var metadata = new byte[32];
			var title = Encoding.UTF8.GetBytes("StreamTitle='Synthetic';");
			Array.Copy(title, metadata, title.Length);
			var fixture = new byte[] { 10, 20, 30, 40, 2 }.Concat(metadata)
				.Concat(new byte[] { 50, 60, 70, 80, 0 }).ToArray();
			using var input = new FragmentedStream(fixture);
			string observed = null;
			producer.OnSongUpdated += (_, e) => observed = e.Title;
			Assert.IsTrue(producer.StartIcyStream("synthetic", input, 4).Ok);
			Assert.IsTrue(process.Closed.Wait(TimeSpan.FromSeconds(2)));
			Assert.AreEqual("Synthetic", observed);
			CollectionAssert.AreEqual(new byte[] { 10, 20, 30, 40, 50, 60, 70, 80 }, process.Written.ToArray());
		}

		[Test]
		public void HlsCompletionDoesNotReconnectEvenWhenDurationExceedsOutput()
		{
			using var process = new FixtureProcess();
			int starts = 0, endings = 0;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () =>
			{
				starts++;
				return process;
			});
			producer.OnSongEnd += (sender, args) => endings++;
			producer.AudioStart("https://example.invalid/fixture.m3u8").GetAwaiter().GetResult();
			var args = process.Arguments.ToList();
			Assert.AreEqual("0", args[args.IndexOf("-live_start_index") + 1]);
			Assert.Greater(args.IndexOf("-ss"), args.IndexOf("-i"));
			var buffer = new byte[8];
			Assert.AreEqual(4, producer.Read(buffer, 0, buffer.Length, out _));
			process.Exited = true;
			Assert.AreEqual(0, producer.Read(buffer, 0, buffer.Length, out _));
			Assert.AreEqual(1, starts);
			Assert.AreEqual(1, endings);
		}

		[TestCase(2, 2)]
		[TestCase(8, 4)]
		[Timeout(5000)]
		public void IcyReadFaultRetiresFrameInsteadOfGuessingAudioBoundary(int faultOffset, int audioBytes)
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			var metadata = new byte[32];
			var title = Encoding.UTF8.GetBytes("StreamTitle='Synthetic';");
			Array.Copy(title, metadata, title.Length);
			var fixture = new byte[] { 10, 20, 30, 40, 2 }.Concat(metadata)
				.Concat(new byte[] { 50, 60, 70, 80, 0 }).ToArray();
			using var input = new FaultAfterBytesStream(fixture, faultOffset);
			int updates = 0;
			producer.OnSongUpdated += (_, e) => Interlocked.Increment(ref updates);
			Assert.IsTrue(producer.StartIcyStream("synthetic", input, 4).Ok);
			Assert.IsTrue(process.Closed.Wait(TimeSpan.FromSeconds(2)), "Faulted reader did not retire");
			Assert.AreEqual(0, input.ReadsAfterFault, "Reader must never attempt a guessed frame boundary");
			Assert.AreEqual(0, Volatile.Read(ref updates));
			CollectionAssert.AreEqual(fixture.Take(audioBytes).ToArray(), process.Written.ToArray());
			producer.AudioStop();
			Assert.AreEqual(1, process.DisposeCalls);
		}

		[Test]
		[Timeout(5000)]
		public void IcyMetadataSubscriberFailureDoesNotCorruptFollowingAudio()
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			var metadata = new byte[32];
			var title = Encoding.UTF8.GetBytes("StreamTitle='Synthetic';");
			Array.Copy(title, metadata, title.Length);
			var fixture = new byte[] { 10, 20, 30, 40, 2 }.Concat(metadata)
				.Concat(new byte[] { 50, 60, 70, 80, 0 }).ToArray();
			using var input = new FragmentedStream(fixture);
			producer.OnSongUpdated += (_, e) => throw new InvalidOperationException("fixture callback");
			Assert.IsTrue(producer.StartIcyStream("synthetic", input, 4).Ok);
			Assert.IsTrue(process.Closed.Wait(TimeSpan.FromSeconds(2)));
			CollectionAssert.AreEqual(new byte[] { 10, 20, 30, 40, 50, 60, 70, 80 }, process.Written.ToArray());
			producer.AudioStop();
			Assert.AreEqual(1, process.DisposeCalls);
		}

		private sealed class FaultAfterBytesStream : MemoryStream
		{
			private readonly int faultOffset;
			private bool faulted;
			private int readsAfterFault;
			public int ReadsAfterFault => Volatile.Read(ref readsAfterFault);
			public FaultAfterBytesStream(byte[] content, int faultOffset) : base(content)
				=> this.faultOffset = faultOffset;
			public override int Read(byte[] buffer, int offset, int count)
			{
				if (faulted)
				{
					Interlocked.Increment(ref readsAfterFault);
					return base.Read(buffer, offset, count);
				}
				if (Position >= faultOffset)
				{
					faulted = true;
					throw new IOException("synthetic partial-frame transport fault");
				}
				return base.Read(buffer, offset, Math.Min(count, faultOffset - (int)Position));
			}
		}

		private sealed class FragmentedStream : MemoryStream
		{
			public FragmentedStream(byte[] content) : base(content) { }
			public override int Read(byte[] buffer, int offset, int count) =>
				base.Read(buffer, offset, Math.Min(3, count));
		}

		private sealed class FixtureProcess : IFfmpegProcess
		{
			private volatile bool started;
			private int disposeCalls;
			public int DisposeCalls => Volatile.Read(ref disposeCalls);
			public ManualResetEventSlim Closed { get; } = new ManualResetEventSlim();
			public MemoryStream Written { get; } = new MemoryStream();
			public bool Exited { get; set; }
			public IReadOnlyList<string> Arguments { get; private set; } = Array.Empty<string>();
			public bool HasExited => Exited || DisposeCalls != 0;
			public Stream Input => started ? Written : throw new InvalidOperationException("Not started");
			public Stream Output { get; } = new MemoryStream(new byte[] { 1, 2, 3, 4 });
			public void Start(string executable, IReadOnlyList<string> arguments, Action<string> onErrorLine)
			{
				Arguments = arguments;
				started = true;
				onErrorLine("Duration: 00:01:00.00");
			}
			public void BeginErrorRead() { }
			public void Dispose()
			{
				Interlocked.Increment(ref disposeCalls);
				Closed.Set();
			}
		}
	}
}
