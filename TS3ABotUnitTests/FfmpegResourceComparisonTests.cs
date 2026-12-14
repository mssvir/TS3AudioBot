using NUnit.Framework;
using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class FfmpegResourceComparisonTests
	{
		// Run each backend in a fresh testhost, with identical work and no other
		// concurrent benchmark. Host metrics exclude FFmpeg child CPU and RSS.
		[Test]
		[Category("ResourceBenchmark")]
		[Timeout(45000)]
		public void SyntheticFanoutResourceSample()
		{
			var backend = Environment.GetEnvironmentVariable("MSSV_BENCH_BACKEND");
			if (backend == null) Assert.Ignore("Explicit benchmark execution required");
			Assert.IsTrue(backend == "managed" || backend == "native");
			var executable = Environment.GetEnvironmentVariable("MSSV_TEST_FFMPEG");
			Assert.IsTrue(!string.IsNullOrEmpty(executable) && Path.IsPathRooted(executable) && File.Exists(executable));
			var runtime = Environment.GetEnvironmentVariable("MSSV_TEST_EXPECT_RUNTIME");
			if (!string.IsNullOrEmpty(runtime)) Assert.AreEqual(runtime, Environment.Version.ToString());
			Func<IFfmpegProcess> create = backend == "native"
				? (Func<IFfmpegProcess>)(() => new NativeFfmpegProcess())
				: () => new ManagedFfmpegProcess();
			var argv = new[] { "-hide_banner", "-nostats", "-loglevel", "error",
				"-filter_threads", "1", "-threads", "1", "-re", "-f", "lavfi",
				"-i", "sine=frequency=440:sample_rate=48000", "-t", "2",
				"-ac", "2", "-ar", "48000", "-f", "s16le", "-acodec", "pcm_s16le", "-threads", "1", "pipe:1" };
			const int fanout = 4;
			const int expectedBytes = 2 * 48000 * 2 * 2;

			// Prime process startup and hash implementation before measuring.
			var expected = Decode(create, executable!, argv, expectedBytes);
			using var host = Process.GetCurrentProcess();
			host.Refresh();
			long initialRss = host.WorkingSet64;
			int initialThreads = host.Threads.Count;
			var initialCpu = host.TotalProcessorTime;
			var watch = Stopwatch.StartNew();
			var tasks = Enumerable.Range(0, fanout).Select(_ => Task.Factory.StartNew(
				() => Decode(create, executable!, argv, expectedBytes),
				CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default)).ToArray();
			long peakRss = initialRss;
			int peakThreads = initialThreads;
			while (!Task.WaitAll(tasks, 100))
			{
				host.Refresh();
				peakRss = Math.Max(peakRss, host.WorkingSet64);
				peakThreads = Math.Max(peakThreads, host.Threads.Count);
				Assert.Less(watch.Elapsed.TotalSeconds, 25, "Synthetic fan-out deadline");
			}
			watch.Stop();
			host.Refresh();
			peakRss = Math.Max(peakRss, host.WorkingSet64);
			peakThreads = Math.Max(peakThreads, host.Threads.Count);
			foreach (var task in tasks) Assert.AreEqual(expected, task.Result);
			var cpuMs = (host.TotalProcessorTime - initialCpu).TotalMilliseconds;
			TestContext.WriteLine(string.Format(CultureInfo.InvariantCulture,
				"MSSV_RESOURCE_SAMPLE backend={0} runtime={1} fanout={2} pcm_bytes={3} sha256={4} elapsed_ms={5:F1} host_cpu_ms={6:F1} host_initial_rss_bytes={7} host_peak_rss_bytes={8} host_initial_threads={9} host_peak_threads={10}",
				backend, Environment.Version, fanout, expectedBytes * fanout, expected,
				watch.Elapsed.TotalMilliseconds, cpuMs, initialRss, peakRss, initialThreads, peakThreads));
		}

		private static string Decode(Func<IFfmpegProcess> create, string executable, string[] argv, int expectedBytes)
		{
			using var process = create();
			process.Start(executable, argv, _ => { });
			process.BeginErrorRead();
			using var digest = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
			var buffer = new byte[8192];
			int total = 0;
			for (;;)
			{
				int read = process.Output.Read(buffer, 0, buffer.Length);
				if (read == 0) break;
				total += read;
				Assert.LessOrEqual(total, expectedBytes);
				digest.AppendData(buffer, 0, read);
			}
			Assert.AreEqual(expectedBytes, total);
			Assert.IsTrue(SpinWait.SpinUntil(() => process.HasExited, TimeSpan.FromSeconds(3)), "FFmpeg session must finalize");
			return BitConverter.ToString(digest.GetHashAndReset()).Replace("-", "").ToLowerInvariant();
		}
	}
}
