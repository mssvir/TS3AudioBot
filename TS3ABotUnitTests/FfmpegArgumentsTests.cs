using NUnit.Framework;
using System;
using TS3AudioBot.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class FfmpegArgumentsTests
	{
		[Test]
		public void UrlRemainsOneLiteralArgument()
		{
			const string url = "https://example.invalid/a b?q=\"x\"&v=1";
			CollectionAssert.AreEqual(new[] {
				"-hide_banner", "-nostats", "-threads", "1", "-i", url,
				"-ac", "2", "-ar", "48000", "-f", "s16le", "-acodec", "pcm_s16le", "pipe:1"
			}, FfmpegArguments.ForUrl(url, TimeSpan.Zero));
		}

		[Test]
		public void LegacySeekPlacementIsPreserved()
		{
			CollectionAssert.AreEqual(new[] {
				"-ss", "01:02:03.456", "-hide_banner", "-nostats", "-threads", "1", "-i", "input",
				"-ac", "2", "-ar", "48000", "-f", "s16le", "-acodec", "pcm_s16le", "pipe:1",
				"-ss", "01:02:03.456"
			}, FfmpegArguments.ForUrl("input", new TimeSpan(0, 1, 2, 3, 456)));
		}

		[Test]
		public void IcyReadsFromStdinAndWritesPcmToStdout()
		{
			CollectionAssert.AreEqual(FfmpegArguments.ForUrl("pipe:0", TimeSpan.Zero), FfmpegArguments.ForIcy());
		}
	}
}
