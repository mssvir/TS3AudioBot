using NUnit.Framework;
using System;
using TS3AudioBot.Audio;
using System.Runtime.InteropServices;
using TSLib.Full;

namespace TS3ABotUnitTests
{
    [TestFixture]
    public class NativeQuickLzParityTests
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int Codec([In] byte[] input, uint size, [Out] byte[] output,
            uint capacity, out uint written);

        [Test]
        public void ManagedAndNativeQuickLzWireParity()
        {
            if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux) ||
                System.Environment.GetEnvironmentVariable("MSSV_TEST_NATIVE_SESSION") != "1")
                Assert.Ignore("Explicit pinned native integration run required");
            var library = NativeSessionLibrary.GetHandle();
            try
            {
                var encode = Marshal.GetDelegateForFunctionPointer<Codec>(
                    NativeLibrary.GetExport(library, "mssv_quicklz_encode"));
                var decode = Marshal.GetDelegateForFunctionPointer<Codec>(
                    NativeLibrary.GetExport(library, "mssv_quicklz_decode"));
                int count = 0;
                foreach (int length in new[] {0, 1, 10, 11, 30, 31, 32, 63, 127,
                    215, 216, 217, 487, 489, 1024, 4096, 65536})
                {
                    for (int mode = 0; mode < 4; mode++)
                    {
                        var input = new byte[length];
                        uint random = 0x12345678;
                        for (int i = 0; i < length; i++)
                        {
                            random ^= random << 13;
                            random ^= random >> 17;
                            random ^= random << 5;
                            input[i] = mode == 0 ? (byte)0 : mode == 1 ? (byte)"abc"[i % 3] :
                                mode == 2 ? (byte)random : (i % 97 < 80 ? (byte)(i % 5) : (byte)random);
                        }
                        var managed = QuickerLz.Compress(input, 1).ToArray();
                        var native = new byte[length + 9 + 4 * (length / 31 + 1)];
                        var label = $"length={length} mode={mode}";
                        Assert.That(encode(input, (uint)length, native, (uint)native.Length,
                            out uint written), Is.EqualTo(0), label);
                        Assert.That(written, Is.EqualTo(managed.Length), label);
                        CollectionAssert.AreEqual(managed, native.AsSpan(0, (int)written).ToArray(), label);
                        var output = new byte[length];
                        Assert.That(decode(managed, (uint)managed.Length, output, (uint)length,
                            out uint decoded), Is.EqualTo(0), label);
                        Assert.That(decoded, Is.EqualTo(length), label);
                        CollectionAssert.AreEqual(input, output, label);
                        CollectionAssert.AreEqual(input, QuickerLz.Decompress(native.AsSpan(0, (int)written),
                            1024 * 1024), label);
                        count++;
                    }
                }
                Assert.That(count, Is.EqualTo(68));
                Console.WriteLine("MSSV_QUICKLZ_WIRE_PARITY_CASES=" + count);
            }
            finally { GC.KeepAlive(library); }
        }
    }
}
