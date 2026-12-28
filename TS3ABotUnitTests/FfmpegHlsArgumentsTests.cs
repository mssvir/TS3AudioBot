using NUnit.Framework;
using System;
using System.Linq;
using TS3AudioBot.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class FfmpegHlsArgumentsTests
	{
		[Test]
		public void HlsStartsAtFirstSegmentAndKeepsLiteralValues()
		{
			var url = "https://example.invalid/a b.m3u8?x=1&y=2";
			var args = FfmpegArguments.ForHls(url, TimeSpan.Zero, "/tmp/test cookies", new[] { "-rw_timeout", "1000" }).ToList();
			Assert.AreEqual("0", args[args.IndexOf("-http_persistent") + 1]);
			Assert.AreEqual("0", args[args.IndexOf("-multiple_requests") + 1]);
			Assert.AreEqual("0", args[args.IndexOf("-live_start_index") + 1]);
			Assert.AreEqual("/tmp/test cookies", args[args.IndexOf("-cookies") + 1]);
			Assert.AreEqual(url, args[args.IndexOf("-i") + 1]);
			Assert.AreEqual("00:00:00.000", args[args.IndexOf("-ss") + 1]);
			Assert.Greater(args.IndexOf("-ss"), args.IndexOf("-i"));
			Assert.Less(args.IndexOf("-rw_timeout"), args.IndexOf("-i"));
			StringAssert.Contains("\r\nReferer: ", args[args.IndexOf("-headers") + 1]);
			Assert.AreEqual("pipe:1", args.Last());
		}

		[Test]
		public void HlsSeekStaysAfterInputWithoutLiveStartIndex()
		{
			var args = FfmpegArguments.ForHls("input.m3u8", TimeSpan.FromSeconds(12.5), null, Array.Empty<string>()).ToList();
			Assert.IsFalse(args.Contains("-live_start_index"));
			Assert.IsFalse(args.Contains("-cookies"));
			Assert.AreEqual("00:00:12.500", args[args.IndexOf("-ss") + 1]);
			Assert.Greater(args.IndexOf("-ss"), args.IndexOf("-i"));
		}

		[Test]
		public void CustomOptionsPreserveQuotedValues()
		{
			Assert.IsTrue(FfmpegArguments.TryParseHlsOptions("-user_agent \"test agent\" -rw_timeout 1000", out var args));
			CollectionAssert.AreEqual(new[] { "-user_agent", "test agent", "-rw_timeout", "1000" }, args);
		}

		[TestCase("-x \"unclosed")]
		[TestCase("-x one;two")]
		[TestCase("-x ../path")]
		public void InvalidOptionsUseEmptyDefaults(string input)
		{
			Assert.IsFalse(FfmpegArguments.TryParseHlsOptions(input, out var args));
			Assert.IsEmpty(args);
		}
	}
}
