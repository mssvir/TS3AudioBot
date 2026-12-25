using NUnit.Framework;
using System;
using System.IO;
using System.Threading;
using TS3AudioBot.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class FfmpegHlsPlaybackTests
	{
		// The self-hosted harness generates a short synthetic playlist and serves
		// it inside its private network namespace. No external media or credentials.
		[TestCase(0)]
		[TestCase(1)]
		[Timeout(30000)]
		public void LocalHlsManagedAndNativeProduceIdenticalPcm(int seekSeconds)
		{
			if (Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SESSION") != "1")
				Assert.Ignore("Explicit native integration run required");
			var expectedRuntime = Environment.GetEnvironmentVariable("MSSV_TEST_EXPECT_RUNTIME");
			if (!string.IsNullOrEmpty(expectedRuntime))
			{
				Assert.AreEqual(expectedRuntime, Environment.Version.ToString(), "Actual runtime inside the testhost");
				TestContext.WriteLine("MSSV_ACTUAL_TEST_RUNTIME=" + Environment.Version);
			}
			var url = Environment.GetEnvironmentVariable("MSSV_TEST_HLS_URL");
			Assert.IsTrue(Uri.TryCreate(url, UriKind.Absolute, out var uri)
				&& uri.Scheme == "http" && uri.Host == "127.0.0.1"
				&& uri.AbsolutePath == "/fixture.m3u8", "A loopback-only synthetic playlist is required");
			var ffmpeg = Environment.GetEnvironmentVariable("MSSV_TEST_FFMPEG");
			Assert.IsTrue(!string.IsNullOrEmpty(ffmpeg) && Path.IsPathRooted(ffmpeg) && File.Exists(ffmpeg));
			var arguments = FfmpegArguments.ForHls(url!, TimeSpan.FromSeconds(seekSeconds), null, Array.Empty<string>());
			var managed = Decode(ffmpeg!, arguments, () => new ManagedFfmpegProcess());
			var native = Decode(ffmpeg!, arguments, () => new NativeFfmpegProcess());
			Assert.Greater(managed.Length, 192000, "At least one second of stereo PCM");
			Assert.AreEqual(0, managed.Length % 4, "Complete stereo PCM frames");
			CollectionAssert.AreEqual(managed, native, "Managed/native bytes must match for the same HLS input and seek");
		}

		private static byte[] Decode(string executable, System.Collections.Generic.IReadOnlyList<string> arguments,
			Func<IFfmpegProcess> create)
		{
			using var process = create();
			process.Start(executable, arguments, _ => { });
			process.BeginErrorRead();
			using var output = new MemoryStream();
			var buffer = new byte[8192];
			for (;;)
			{
				int read = process.Output.Read(buffer, 0, buffer.Length);
				if (read == 0) break;
				Assert.LessOrEqual(output.Length + read, 2 * 1024 * 1024, "Synthetic output must be bounded");
				output.Write(buffer, 0, read);
			}
			Assert.IsTrue(SpinWait.SpinUntil(() => process.HasExited, TimeSpan.FromSeconds(3)), "Process group must finish");
			return output.ToArray();
		}
	}
}
