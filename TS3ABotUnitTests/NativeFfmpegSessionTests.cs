using NUnit.Framework;
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using TS3AudioBot.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class NativeFfmpegSessionTests
	{
		[Test]
		public void ValidationRejectsAmbiguousAndOversizedArguments()
		{
			Assert.Throws<ArgumentException>(() => NativeFfmpegSession.ValidateArguments("ffmpeg", Array.Empty<string>()));
			Assert.Throws<ArgumentException>(() => NativeFfmpegSession.ValidateArguments("/bin/cat", new[] { "a\0b" }));
			Assert.Throws<ArgumentException>(() => NativeFfmpegSession.ValidateArguments("/bin/cat", new[] { new string('x', 65536) }));
			Assert.Throws<ArgumentException>(() => NativeFfmpegSession.ValidateArguments("/bin/cat", new string[257]));
			Assert.DoesNotThrow(() => NativeFfmpegSession.ValidateArguments("/bin/cat", new[] { "a b", "a\"b", "صوت" }));
		}

		private static void RequireNativeTest()
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux) ||
				Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SESSION") != "1")
				Assert.Ignore("Explicit Linux native-session integration run required");
		}

		[Test]
		[Timeout(10000)]
		public void NativeSessionTransfersStreamsAndRetainsDuration()
		{
			RequireNativeTest();
			using var session = NativeFfmpegSession.Open("/bin/sh",
				new[] { "-c", "printf 'Duration: 00:01:02.34, metadata\\n' >&2; cat" });
			using var input = session.TakeInput();
			using var output = session.TakeOutput();
			Assert.Throws<InvalidOperationException>(() => session.TakeOutput());
			var payload = Encoding.UTF8.GetBytes("synthetic صوت\n");
			input.Write(payload, 0, payload.Length);
			input.Dispose();
			using var reader = new StreamReader(output);
			Assert.AreEqual("synthetic صوت\n", reader.ReadToEnd());
			Assert.IsTrue(SpinWait.SpinUntil(() => session.HasExited, TimeSpan.FromSeconds(3)));
			Assert.AreEqual(TimeSpan.FromMilliseconds(62340), session.Duration);
			session.Stop();
		}

		[Test]
		public void MissingNativeExecutablePreservesErrno()
		{
			RequireNativeTest();
			var error = Assert.Throws<Win32Exception>(() =>
				NativeFfmpegSession.Open("/mssv/missing-binary", Array.Empty<string>()));
			Assert.AreEqual(2, error.NativeErrorCode);
		}
	}
}
