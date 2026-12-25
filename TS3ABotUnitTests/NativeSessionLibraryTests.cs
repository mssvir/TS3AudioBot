using NUnit.Framework;
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using TS3AudioBot.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class NativeSessionLibraryTests
	{
		private string directory;
		private string path;
		private byte[] payload;
		private string digest;

		[SetUp]
		public void SetUp()
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux) ||
				(RuntimeInformation.ProcessArchitecture != Architecture.X64 &&
				 RuntimeInformation.ProcessArchitecture != Architecture.Arm64))
				Assert.Ignore("Pinned image validation requires Linux x64 or arm64");

			directory = Path.Combine(Path.GetTempPath(), "mssv-native-image-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(directory);
			path = Path.Combine(directory, "fixture.so");
			// This is ordinary data, never passed to dlopen.
			payload = new byte[] { 1, 2, 3, 4, 5 };
			File.WriteAllBytes(path, payload);
			Assert.AreEqual(0, Chmod(path, 0x180)); // 0600, independent of umask
			using var sha = SHA256.Create();
			digest = Convert.ToHexString(sha.ComputeHash(payload));
		}

		[TearDown]
		public void TearDown()
		{
			if (directory != null && Directory.Exists(directory))
				Directory.Delete(directory, true);
		}

		[Test]
		public void VerifiedFileReturnsTheHashedBytesAtOffsetZero()
		{
			using var file = NativeSessionLibrary.OpenVerified(path, digest);
			Assert.AreEqual(0, file.Position);
			using var copy = new MemoryStream();
			file.CopyTo(copy);
			CollectionAssert.AreEqual(payload, copy.ToArray());
		}

		[Test]
		public void VerifiedFileSurvivesPathReplacement()
		{
			using var file = NativeSessionLibrary.OpenVerified(path, digest);
			File.Move(path, path + ".old");
			File.WriteAllBytes(path, new byte[] { 9, 9, 9 });
			using var copy = new MemoryStream();
			file.CopyTo(copy);
			CollectionAssert.AreEqual(payload, copy.ToArray());
		}

		[Test]
		public void RejectsWrongDigest()
		{
			Assert.Throws<InvalidDataException>(() =>
			{
				using var file = NativeSessionLibrary.OpenVerified(path, new string('0', 64));
			});
		}

		[TestCase(null)]
		[TestCase("")]
		[TestCase("fixture.so")]
		[TestCase("/tmp/../fixture.so")]
		public void RejectsMissingRelativeOrNoncanonicalPath(string invalid)
		{
			Assert.Throws<ArgumentException>(() =>
			{
				using var file = NativeSessionLibrary.OpenVerified(invalid, digest);
			});
		}

		[TestCase(null)]
		[TestCase("")]
		[TestCase("abcd")]
		[TestCase("zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz")]
		public void RejectsMissingOrMalformedDigest(string invalid)
		{
			Assert.Throws<ArgumentException>(() =>
			{
				using var file = NativeSessionLibrary.OpenVerified(path, invalid);
			});
		}

		[Test]
		public void RejectsFinalSymlink()
		{
			string link = Path.Combine(directory, "link.so");
			File.CreateSymbolicLink(link, path);
			Assert.Throws<Win32Exception>(() =>
			{
				using var file = NativeSessionLibrary.OpenVerified(link, digest);
			});
		}

		[Test]
		public void RejectsGroupOrOtherWritableImage()
		{
			foreach (uint mode in new uint[] { 0x190, 0x182 }) // 0620, 0602
			{
				Assert.AreEqual(0, Chmod(path, mode));
				Assert.Throws<IOException>(() =>
				{
					using var file = NativeSessionLibrary.OpenVerified(path, digest);
				});
			}
		}

		[Test]
		public void RejectsDirectoryAndEmptyFile()
		{
			Assert.Throws<IOException>(() =>
			{
				using var file = NativeSessionLibrary.OpenVerified(directory, digest);
			});
			File.WriteAllBytes(path, Array.Empty<byte>());
			Assert.Throws<IOException>(() =>
			{
				using var file = NativeSessionLibrary.OpenVerified(path, digest);
			});
		}

		[Test]
		public void RejectsOversizedSparseFileBeforeHashing()
		{
			using (var file = File.OpenWrite(path))
				file.SetLength(64L * 1024 * 1024 + 1);
			Assert.Throws<IOException>(() =>
			{
				using var file = NativeSessionLibrary.OpenVerified(path, digest);
			});
		}

		[Test]
		[Timeout(3000)]
		public void RejectsFifoWithoutBlocking()
		{
			string fifo = Path.Combine(directory, "fixture.fifo");
			Assert.AreEqual(0, Mkfifo(fifo, 0x180));
			Assert.Throws<IOException>(() =>
			{
				using var file = NativeSessionLibrary.OpenVerified(fifo, digest);
			});
		}

		[DllImport("libc", EntryPoint = "chmod", SetLastError = true)]
		private static extern int Chmod([MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint mode);
		[DllImport("libc", EntryPoint = "mkfifo", SetLastError = true)]
		private static extern int Mkfifo([MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint mode);
	}
}
