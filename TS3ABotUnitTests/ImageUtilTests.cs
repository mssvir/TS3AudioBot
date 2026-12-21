using System.IO;
using System.Threading.Tasks;
using NUnit.Framework;
using SixLabors.ImageSharp;
using SixLabors.ImageSharp.PixelFormats;
using TS3AudioBot.Helper;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class ImageUtilTests
	{
		[TestCase(640, 320, 320, 160)]
		[TestCase(80, 40, 80, 40)]
		public async Task LocalPngResizesAndProducesJpeg(int width, int height, int expectedWidth, int expectedHeight)
		{
			using var image = new Image<Rgba32>(width, height);
			using var source = new MemoryStream();
			image.SaveAsPng(source);
			source.Position = 0;
			using var result = await ImageUtil.ResizeImageSave(source);
			Assert.AreEqual("image/jpeg", result.Mime);
			using var decoded = Image.Load(result.Stream);
			Assert.AreEqual(expectedWidth, decoded.Width);
			Assert.AreEqual(expectedHeight, decoded.Height);
		}
	}
}
