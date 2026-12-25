// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using TS3AudioBot.Audio;
using TS3AudioBot.Config;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class ActualIcyDecoderTests
	{
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint ActiveSessions();

		private static uint NativeActiveCount()
		{
			var export = NativeLibrary.GetExport(NativeSessionLibrary.GetHandle(), "mssv_session_active_count");
			return Marshal.GetDelegateForFunctionPointer<ActiveSessions>(export)();
		}

		private static byte[] IcyWave(out byte[] expected)
		{
			// Two complete 20 ms frames, stereo signed PCM, synthetic nonzero samples.
			using var pcm = new MemoryStream();
			using (var writer = new BinaryWriter(pcm, Encoding.ASCII, true))
				for (int i = 0; i < 1920; i++)
				{
					writer.Write((short)(i % 251 * 40 - 5000));
					writer.Write((short)(5000 - i % 251 * 40));
				}
			expected = pcm.ToArray();
			using var wave = new MemoryStream();
			using (var writer = new BinaryWriter(wave, Encoding.ASCII, true))
			{
				writer.Write(Encoding.ASCII.GetBytes("RIFF"));
				writer.Write(36 + expected.Length);
				writer.Write(Encoding.ASCII.GetBytes("WAVEfmt "));
				writer.Write(16); writer.Write((short)1); writer.Write((short)2);
				writer.Write(48000); writer.Write(192000);
				writer.Write((short)4); writer.Write((short)16);
				writer.Write(Encoding.ASCII.GetBytes("data"));
				writer.Write(expected.Length); writer.Write(expected);
			}
			return wave.ToArray();
		}

		[TestCase(false)]
		[TestCase(true)]
		[Timeout(15000)]
		public void ActualIcyWaveDrainsExactPcmAndReleasesProcess(bool native)
		{
			var executable = Environment.GetEnvironmentVariable("MSSV_TEST_FFMPEG");
			if (string.IsNullOrEmpty(executable)) Assert.Ignore("Explicit actual FFmpeg qualification required");
			Assert.IsTrue(Path.IsPathRooted(executable) && File.Exists(executable));
			if (native)
			{
				Assert.AreEqual("1", Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SESSION"));
				Assert.AreEqual(0u, NativeActiveCount());
			}

			var config = new ConfToolsFfmpeg();
			config.Path.Value = executable;
			using IFfmpegProcess process = native ? (IFfmpegProcess)new NativeFfmpegProcess() : new ManagedFfmpegProcess();
			using var producer = new FfmpegProducer(config, null, default, () => process);
			var wave = IcyWave(out var expected);
			// Inject zero-length ICY metadata at every 4-byte boundary;
			// the real producer must remove all of it before the decoder.
			Assert.AreEqual(0, wave.Length % 4);
			using var wire = new MemoryStream();
			for (int offset = 0; offset < wave.Length; offset += 4)
			{
				wire.Write(wave, offset, 4);
				wire.WriteByte(0);
			}
			wire.Position = 0;
			Assert.IsTrue(producer.StartIcyStream("synthetic", wire, 4).Ok);
			try
			{
				var actual = new byte[expected.Length];
				int count = 0;
				while (count < actual.Length)
				{
					int read = producer.Read(actual, count, actual.Length - count, out _);
					Assert.Greater(read, 0, "PCM tail must not be lost at clean ICY EOF");
					count += read;
				}
				CollectionAssert.AreEqual(expected, actual, "decoder PCM must be byte-exact");
				// Read directly from the captured output only to confirm no extra
				// bytes, without initiating a real remote radio reconnect.
				Assert.AreEqual(-1, process.Output.ReadByte());
				Assert.IsTrue(SpinWait.SpinUntil(() => process.HasExited, TimeSpan.FromSeconds(3)));
			}
			finally { producer.AudioStop(); }
			Assert.IsNull(producer.Position);
			if (native) Assert.AreEqual(0u, NativeActiveCount(), "no native session leak");
		}
	}
}
