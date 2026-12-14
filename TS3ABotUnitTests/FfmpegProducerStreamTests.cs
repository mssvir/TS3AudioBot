using NUnit.Framework;
using System;
using System.Collections.Generic;
using System.IO;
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

		private sealed class FixtureProcess : IFfmpegProcess
		{
			private volatile bool started;
			private int disposeCalls;
			public int DisposeCalls => Volatile.Read(ref disposeCalls);
			public ManualResetEventSlim Closed { get; } = new ManualResetEventSlim();
			public MemoryStream Written { get; } = new MemoryStream();
			public bool HasExited => DisposeCalls != 0;
			public Stream Input => started ? Written : throw new InvalidOperationException("Not started");
			public Stream Output { get; } = new MemoryStream(new byte[] { 1, 2, 3, 4 });
			public void Start(string executable, IReadOnlyList<string> arguments, Action<string> onErrorLine) => started = true;
			public void BeginErrorRead() { }
			public void Dispose()
			{
				Interlocked.Increment(ref disposeCalls);
				Closed.Set();
			}
		}
	}
}
