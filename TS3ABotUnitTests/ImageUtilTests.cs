using System;
using System.IO;
using System.Runtime.CompilerServices;
using System.Text;
using System.Threading.Tasks;
using ImageMagick;
using NUnit.Framework;
using TS3AudioBot;
using TS3AudioBot.Helper;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class ImageUtilTests
	{
		[OneTimeSetUp]
		public void SetUpImagePolicy()
		{
			RuntimeHelpers.RunClassConstructor(typeof(ImageUtil).TypeHandle);
		}

		[TestCase(640, 320, 320, 160)]
		[TestCase(80, 40, 80, 40)]
		public async Task LocalPngResizesAndProducesJpeg(int width, int height, int expectedWidth, int expectedHeight)
		{
			using var image = MakeImage(width, height, 0x80);
			using var source = new MemoryStream();
			image.Write(source, MagickFormat.Png);
			source.Position = 0;
			using var result = await ImageUtil.ResizeImageSave(source);
			Assert.AreEqual("image/jpeg", result.Mime);
			using var decoded = new MagickImage(result.Stream);
			Assert.AreEqual(MagickFormat.Jpeg, decoded.Format);
			Assert.AreEqual(expectedWidth, decoded.Width);
			Assert.AreEqual(expectedHeight, decoded.Height);
		}

		[TestCase(MagickFormat.Jpeg)]
		[TestCase(MagickFormat.Bmp)]
		[TestCase(MagickFormat.WebP)]
		[TestCase(MagickFormat.Tiff)]
		[TestCase(MagickFormat.Gif)]
		[TestCase(MagickFormat.Ppm)]
		[TestCase(MagickFormat.Qoi)]
		public async Task SingleFrameRasterFormatsProduceJpeg(MagickFormat format)
		{
			using var image = MakeImage(64, 32, 0x80);
			using var source = new MemoryStream();
			image.Write(source, format);
			source.Position = 0;
			using var result = await ImageUtil.ResizeImageSave(source);
			Assert.AreEqual("image/jpeg", result.Mime);
			using var decoded = new MagickImage(result.Stream);
			Assert.AreEqual(64, decoded.Width);
			Assert.AreEqual(32, decoded.Height);
		}

		[Test]
		public async Task AnimatedGifKeepsFramesAndTimingWhenResized()
		{
			using var images = new MagickImageCollection();
			images.Add(MakeImage(640, 320, 0x20));
			images.Add(MakeImage(640, 320, 0xE0));
			images[0].AnimationDelay = 12;
			images[1].AnimationDelay = 24;
			using var source = new MemoryStream();
			images.Write(source, MagickFormat.Gif);
			source.Position = 0;
			using var result = await ImageUtil.ResizeImageSave(source);
			Assert.AreEqual("image/gif", result.Mime);
			using var decoded = new MagickImageCollection(result.Stream);
			Assert.AreEqual(2, decoded.Count);
			Assert.AreEqual(12, decoded[0].AnimationDelay);
			Assert.AreEqual(24, decoded[1].AnimationDelay);
			decoded.Coalesce();
			foreach (var frame in decoded)
			{
				Assert.AreEqual(320, frame.Width);
				Assert.AreEqual(160, frame.Height);
			}
		}

		[TestCase("")]
		[TestCase("not an image")]
		[TestCase("<svg xmlns='http://www.w3.org/2000/svg' width='1' height='1'/>")]
		public void NonRasterInputsAreRejected(string data)
		{
			Assert.ThrowsAsync<AudioBotException>(async () =>
			{
				using var result = await ImageUtil.ResizeImageSave(new MemoryStream(Encoding.UTF8.GetBytes(data)));
			});
		}

		[Test]
		public void ImportedImageLimitsArePreserved()
		{
			var header = Encoding.ASCII.GetBytes("P6\n10001 1\n255\n");
			var tooWide = new byte[header.Length + 10001 * 3];
			header.CopyTo(tooWide, 0);
			Assert.ThrowsAsync<AudioBotException>(async () =>
			{
				using var result = await ImageUtil.ResizeImageSave(new MemoryStream(tooWide));
			});
			Assert.ThrowsAsync<AudioBotException>(async () =>
			{
				using var result = await ImageUtil.ResizeImageSave(new MemoryStream(new byte[10_000_001]));
			});
		}

		private static MagickImage MakeImage(int width, int height, byte value)
		{
			var header = Encoding.ASCII.GetBytes($"P6\n{width} {height}\n255\n");
			var bytes = new byte[header.Length + width * height * 3];
			header.CopyTo(bytes, 0);
			Array.Fill(bytes, value, header.Length, bytes.Length - header.Length);
			return new MagickImage(bytes, MagickFormat.Ppm);
		}
	}
}
