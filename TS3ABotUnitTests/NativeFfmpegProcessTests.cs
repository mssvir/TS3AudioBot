using NUnit.Framework;
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class NativeFfmpegProcessTests
	{
		[Test]
		public void ConfirmedCleanupPermitsFurtherStarts()
		{
			var fence = new NativeFfmpegAdmissionFence();
			Assert.AreEqual(1, fence.Start(() => 1));
			fence.Stop(() => { });
			Assert.AreEqual(2, fence.Start(() => 2));
		}

		[Test]
		public void UnknownCleanupBlocksNewStartsButAllowsFurtherCleanup()
		{
			var fence = new NativeFfmpegAdmissionFence();
			Assert.Throws<IOException>(() => fence.Stop(() => throw new IOException("synthetic stop failure")));
			int starts = 0;
			Assert.Throws<InvalidOperationException>(() => fence.Start(() => ++starts));
			fence.Stop(() => { });
			Assert.Throws<InvalidOperationException>(() => fence.Start(() => ++starts));
			Assert.AreEqual(0, starts);
		}

		[Test]
		public void FailedStartDoesNotByItselfCloseAdmission()
		{
			var fence = new NativeFfmpegAdmissionFence();
			Assert.Throws<IOException>(() => fence.Start<int>(() => throw new IOException("synthetic spawn failure")));
			Assert.AreEqual(1, fence.Start(() => 1));
		}

		[Test]
		[Timeout(10000)]
		public void ConcurrentStartCannotPassAnInProgressFailedStop()
		{
			var fence = new NativeFfmpegAdmissionFence();
			using var stopping = new ManualResetEventSlim();
			using var starting = new ManualResetEventSlim();
			using var finish = new ManualResetEventSlim();
			int starts = 0;
			var stop = Task.Run(() => Assert.Throws<IOException>(() => fence.Stop(() =>
			{
				stopping.Set();
				if (!finish.Wait(TimeSpan.FromSeconds(5)))
					throw new TimeoutException();
				throw new IOException("synthetic stop failure");
			})));
			Task? start = null;
			try
			{
				Assert.IsTrue(stopping.Wait(TimeSpan.FromSeconds(2)));
				start = Task.Run(() =>
				{
					starting.Set();
					Assert.Throws<InvalidOperationException>(() => fence.Start(() => Interlocked.Increment(ref starts)));
				});
				Assert.IsTrue(starting.Wait(TimeSpan.FromSeconds(2)));
				Assert.IsFalse(start.IsCompleted);
			}
			finally { finish.Set(); }
			Assert.IsTrue(stop.Wait(TimeSpan.FromSeconds(2)));
			Assert.IsTrue(start!.Wait(TimeSpan.FromSeconds(2)));
			Assert.AreEqual(0, starts);
		}

		[Test]
		public void DurationFormatMatchesReferenceConsumer()
		{
			Assert.AreEqual("Duration: 01:02:03.45",
				NativeFfmpegProcess.FormatDuration(new TimeSpan(0, 1, 2, 3, 450)));
			Assert.AreEqual("Duration: 25:00:00.00",
				NativeFfmpegProcess.FormatDuration(TimeSpan.FromHours(25)));
		}

		private static void RequireNativeTest()
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux) ||
				Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SESSION") != "1")
				Assert.Ignore("Explicit Linux native-session integration run required");
		}

		[Test]
		[Timeout(10000)]
		public void ExplicitNativeModeTransfersBytesAndStructuredDuration()
		{
			RequireNativeTest();
			using var observed = new ManualResetEventSlim();
			using var process = FfmpegProcessFactory.Create(FfmpegProcessMode.NativeCanary,
				() => new NativeFfmpegProcess());
			string duration = null;
			process.Start("/bin/sh",
				new[] { "-c", "printf 'Duration: 00:01:02.34, private-metadata\\n' >&2; cat" },
				line => { duration = line; observed.Set(); });
			process.BeginErrorRead();
			Assert.IsTrue(observed.Wait(TimeSpan.FromSeconds(3)));
			Assert.AreEqual("Duration: 00:01:02.34", duration);
			var bytes = Encoding.UTF8.GetBytes("pcm fixture\n");
			process.Input.Write(bytes, 0, bytes.Length);
			process.Input.Dispose();
			using var reader = new StreamReader(process.Output);
			Assert.AreEqual("pcm fixture\n", reader.ReadToEnd());
			Assert.IsTrue(SpinWait.SpinUntil(() => process.HasExited, TimeSpan.FromSeconds(3)));
		}

		[Test]
		[Timeout(10000)]
		public void DisposeDuringBlockedReadDoesNotWaitForNaturalExit()
		{
			RequireNativeTest();
			using var process = new NativeFfmpegProcess();
			process.Start("/bin/sleep", new[] { "30" }, _ => { });
			process.BeginErrorRead();
			var output = process.Output;
			using var entered = new ManualResetEventSlim();
			var read = Task.Run(() =>
			{
				entered.Set();
				try { return output.ReadByte() == -1; }
				catch (ObjectDisposedException) { return true; }
				catch (IOException) { return true; }
			});
			Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(1)));
			process.Dispose();
			Assert.IsTrue(read.Wait(TimeSpan.FromSeconds(3)), "blocked reader must be released");
			Assert.IsTrue(read.Result);
			Assert.IsTrue(process.HasExited);
			Assert.DoesNotThrow(() => process.Dispose());
		}
	}
}
