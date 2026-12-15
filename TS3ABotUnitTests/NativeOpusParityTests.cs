using NUnit.Framework;
using System;
using System.Runtime.InteropServices;
using TS3AudioBot.Audio;
using TSLib.Audio.Opus;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class NativeOpusParityTests
	{
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint Version();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Create(uint channels, int bitrate, out IntPtr stream);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate void Destroy(IntPtr stream);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Push(IntPtr stream, IntPtr input, uint inputSize, out uint consumed,
			IntPtr output, uint capacity, out uint packetSize);

		private static T Export<T>(string name) where T : Delegate =>
			Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(NativeSessionLibrary.GetHandle(), name));

		[SetUp]
		public void RequireExplicitOpus()
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux) ||
				Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SESSION") != "1" ||
				Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_OPUS") != "1")
				Assert.Ignore("Explicit pinned native Opus integration run required");
			Assert.IsTrue(BitConverter.IsLittleEndian);
			Assert.AreEqual(1u, Export<Version>("mssv_opus_abi_version")());
			// Runner must independently verify both implementations use the
			// same trusted libopus binary, not merely the same version string.
			TestContext.WriteLine("Managed libopus: " + NativeMethods.Info);
		}

		[TestCase(1, 16384)]
		[TestCase(2, 32768)]
		[TestCase(2, 255000)]
		public void FragmentedNativePacketsMatchManaged(int channels, int bitrate)
		{
			var create = Export<Create>("mssv_opus_create");
			var destroy = Export<Destroy>("mssv_opus_destroy");
			var push = Export<Push>("mssv_opus_push");
			Assert.AreEqual(0, create((uint)channels, bitrate, out var stream));
			Assert.AreNotEqual(IntPtr.Zero, stream);
			try
			{
				using var managed = OpusEncoder.Create(48000, channels,
					channels == 1 ? Application.Voip : Application.Audio);
				managed.Bitrate = bitrate;
				var pcm = new byte[960 * channels * 2];
				var expected = new byte[1275];
				var actual = new byte[1277];
				var random = new Random(9327);
				var pinInput = GCHandle.Alloc(pcm, GCHandleType.Pinned);
				try
				{
					var pinOutput = GCHandle.Alloc(actual, GCHandleType.Pinned);
					try
					{
						for (int frame = 0; frame < 20; frame++)
						{
							random.NextBytes(pcm);
							actual.AsSpan().Fill(0x5a);
							var reference = managed.Encode(pcm, pcm.Length, expected).ToArray();
							var output = IntPtr.Add(pinOutput.AddrOfPinnedObject(), 1);
							int offset = 0;
							while (offset < pcm.Length)
							{
								int fragment = Math.Min(137, pcm.Length - offset);
								int result = push(stream, IntPtr.Add(pinInput.AddrOfPinnedObject(), offset),
									(uint)fragment, out uint consumed, output, 1275, out uint size);
								Assert.AreEqual((uint)fragment, consumed);
								offset += (int)consumed;
								if (offset < pcm.Length)
								{
									Assert.AreEqual(0, result);
									Assert.AreEqual(0u, size);
								}
								else
								{
									Assert.AreEqual(1, result);
									Assert.AreEqual(reference.Length, (int)size);
									CollectionAssert.AreEqual(reference, actual.AsSpan(1, (int)size).ToArray());
								}
								Assert.AreEqual(0x5a, actual[0]);
								Assert.AreEqual(0x5a, actual[actual.Length - 1]);
							}
						}
					}
					finally { pinOutput.Free(); }
				}
				finally { pinInput.Free(); }
			}
			finally { destroy(stream); }
		}

		[Test]
		public void ManagedOutputCapacityAndInputLengthAreBounded()
		{
			using var encoder = OpusEncoder.Create(48000, 2, Application.Audio);
			encoder.Bitrate = 255000;
			var pcm = new byte[3840];
			new Random(42).NextBytes(pcm);
			var output = new byte[64 + 2];
			output.AsSpan().Fill(0x5a);
			var packet = encoder.Encode(pcm, pcm.Length, output.AsSpan(1, 64));
			Assert.LessOrEqual(packet.Length, 64);
			Assert.AreEqual(0x5a, output[0]);
			Assert.AreEqual(0x5a, output[output.Length - 1]);
			Assert.Throws<ArgumentOutOfRangeException>(() => encoder.Encode(pcm, pcm.Length + 4, output));
			Assert.Throws<ArgumentOutOfRangeException>(() => encoder.Encode(pcm, 3, output));
			Assert.Throws<ArgumentException>(() => encoder.Encode(pcm, pcm.Length, Array.Empty<byte>()));
		}
	}
}
