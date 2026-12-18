using NUnit.Framework;
using System;
using System.Runtime.InteropServices;
using TS3AudioBot.Audio;
using TSLib.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class NativePcmParityTests
	{
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate uint Version();
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Gain(IntPtr pcm, uint length, float factor);
		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int Stereo(IntPtr pcm, uint length, uint capacity);

		private static T Export<T>(string name) where T : Delegate =>
			Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(NativeSessionLibrary.GetHandle(), name));

		[SetUp]
		public void RequirePinnedNative()
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux) ||
				Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SESSION") != "1")
				Assert.Ignore("Explicit Linux native-session integration run required");
			Assert.IsTrue(BitConverter.IsLittleEndian, "Managed reference uses native byte order");
			Assert.AreEqual(1u, Export<Version>("mssv_pcm_abi_version")());
		}

		private static int WithPinned(byte[] bytes, Func<IntPtr, int> call)
		{
			var pin = GCHandle.Alloc(bytes, GCHandleType.Pinned);
			try { return call(pin.AddrOfPinnedObject()); }
			finally { pin.Free(); }
		}

		[TestCase(0f)]
		[TestCase(0.00001f)]
		[TestCase(0.1f)]
		[TestCase(0.33333334f)]
		[TestCase(0.5f)]
		[TestCase(0.99999f)]
		[TestCase(1f)]
		[TestCase(1.00001f)]
		[TestCase(1.5f)]
		[TestCase(2f)]
		[TestCase(8f)]
		[TestCase(float.MaxValue)]
		public void EverySigned16BitSampleMatchesManaged(float factor)
		{
			var expected = new byte[65536 * 2 + 2];
			for (int i = 0; i < 65536; i++)
			{
				expected[i * 2] = (byte)(i & 255);
				expected[i * 2 + 1] = (byte)(i >> 8);
			}
			expected[expected.Length - 2] = 0x55;
			expected[expected.Length - 1] = 0xaa;
			var actual = (byte[])expected.Clone();
			// Leave a trailing canary untouched by both implementations.
			VolumePipe.AdjustVolume(expected.AsSpan(0, expected.Length - 2), factor);
			var gain = Export<Gain>("mssv_pcm_adjust_volume");
			Assert.AreEqual(0, WithPinned(actual, p => gain(p, (uint)actual.Length - 2u, factor)));
			CollectionAssert.AreEqual(expected, actual);
		}

		[TestCase(1)]
		[TestCase(960)]
		[TestCase(65536)]
		public void StereoMatchesManagedForValidInput(int samples)
		{
			var expected = new byte[samples * 4 + 2];
			var random = new Random(1234);
			random.NextBytes(expected);
			var actual = (byte[])expected.Clone();
			int length = samples * 2;
			Assert.IsTrue(AudioTools.TryMonoToStereo(expected, ref length));
			Assert.AreEqual(samples * 4, length);
			var stereo = Export<Stereo>("mssv_pcm_mono_to_stereo");
			Assert.AreEqual(0, WithPinned(actual, p => stereo(p, (uint)(samples * 2), (uint)actual.Length)));
			CollectionAssert.AreEqual(expected, actual);
		}
	}
}
