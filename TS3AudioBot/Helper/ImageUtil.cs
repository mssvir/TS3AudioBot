// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017  TS3AudioBot contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the Open Software License v. 3.0
//
// You should have received a copy of the Open Software License along with this
// program. If not, see <https://opensource.org/licenses/OSL-3.0>.

using ImageMagick;
using System;
using System.IO;
using System.Threading.Tasks;

namespace TS3AudioBot.Helper
{
	internal static class ImageUtil
	{
		private static readonly NLog.Logger Log = NLog.LogManager.GetCurrentClassLogger();

		public const int ResizeMaxWidthDefault = 320;

		static ImageUtil()
		{
			// The installed policy restricts decoding to raster formats and disables external delegates.
			var directory = Path.Combine(AppContext.BaseDirectory, "ImagePolicy");
			if (!File.Exists(Path.Combine(directory, "policy.xml")))
				throw new InvalidOperationException("Image processing policy is missing");
			MagickNET.SetEnvironmentVariable("MAGICK_CONFIGURE_PATH", directory);
			ResourceLimits.Width = (ulong)Limits.MaxImageDimension;
			ResourceLimits.Height = (ulong)Limits.MaxImageDimension;
			ResourceLimits.ListLength = 256;
			ResourceLimits.Memory = 512UL * 1024 * 1024;
			ResourceLimits.Disk = 0;
			ResourceLimits.Thread = 1;
		}

		public static async Task<ImageHolder> ResizeImageSave(Stream imgStream, int resizeMaxWidth = ResizeMaxWidthDefault)
		{
			try
			{
				using var limitStream = new LimitStream(imgStream, Limits.MaxImageStreamSize);
				using var mem = new MemoryStream();
				await limitStream.CopyToAsync(mem);
				return ResizeImage(mem.ToArray(), resizeMaxWidth);
			}
			catch (MagickException)
			{
				Log.Debug("Dropping image because of unknown format");
				throw Error.LocalStr("Dropping image because of unknown format"); // TODO
			}
			catch (EntityTooLargeException)
			{
				Log.Debug("Dropping image because too large");
				throw Error.LocalStr("Dropping image because too large"); // TODO
			}
		}

		private static ImageHolder ResizeImage(byte[] data, int resizeMaxWidth)
		{
			if (resizeMaxWidth <= 0)
				throw new ArgumentOutOfRangeException(nameof(resizeMaxWidth));
			var info = data.Length == 0 ? null : MagickFormatInfo.Create(data);
			if (info == null || !info.SupportsReading || !IsRasterFormat(info.ModuleFormat))
				throw Error.LocalStr("Dropping image because of unknown format");

			// The format has been identified from the bytes, never from a caller-supplied path.
			using var images = new MagickImageCollection(data, info.Format);
			if (images.Count == 0)
				throw Error.LocalStr("Dropping image because of unknown format");
			if (images.Count > 1)
				images.Coalesce();

			foreach (var image in images)
			{
				if (image.Width == 0 || image.Height == 0 || image.Width > Limits.MaxImageDimension
					|| image.Height > Limits.MaxImageDimension)
					throw Error.LocalStr("Dropping image because too large");
				if (image.Width > resizeMaxWidth)
				{
					var height = Math.Max(1, (int)((long)resizeMaxWidth * image.Height / image.Width));
					image.Resize(new MagickGeometry((uint)resizeMaxWidth, (uint)height) { IgnoreAspectRatio = true });
					image.ResetPage();
				}
			}
			return SaveAdaptive(images);
		}

		private static bool IsRasterFormat(MagickFormat format)
		{
			switch (format)
			{
			case MagickFormat.Bmp:
			case MagickFormat.Gif:
			case MagickFormat.Icon:
			case MagickFormat.Jpeg:
			case MagickFormat.Png:
			case MagickFormat.Pnm:
			case MagickFormat.Qoi:
			case MagickFormat.Tga:
			case MagickFormat.Tiff:
			case MagickFormat.WebP:
				return true;
			default:
				return false;
			}
		}

		private static ImageHolder SaveAdaptive(MagickImageCollection images)
		{
			var mem = new MemoryStream();
			try
			{
				var animated = images.Count > 1;
				if (animated)
					images.Write(mem, MagickFormat.Gif);
				else
				{
					images[0].Quality = 75;
					images[0].Write(mem, MagickFormat.Jpeg);
				}
				mem.Seek(0, SeekOrigin.Begin);
				return new ImageHolder(mem, animated ? "image/gif" : "image/jpeg");
			}
			catch
			{
				mem.Dispose();
				throw;
			}
		}
	}

	class ImageHolder : IDisposable
	{
		public Stream Stream { get; }
		public string Mime { get; }

		public ImageHolder(Stream stream, string mime)
		{
			Stream = stream;
			Mime = mime;
		}

		public void Dispose() => Stream.Dispose();
	}
}
