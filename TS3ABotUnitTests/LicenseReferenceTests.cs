// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Collections.Generic;
using System.Security.Cryptography;
using TSLib.Full;

namespace TS3ABotUnitTests
{
    // Same synthetic structural corpus as native/tests/ts_license_tests.cpp.
    // The test keys are arbitrary bytes, not valid or trusted license points.
    [TestFixture]
    public class LicenseReferenceTests
    {
        private static byte[] Block(byte kind)
        {
            var bytes = new List<byte>(new byte[42]);
            for (int i = 1; i <= 32; ++i) bytes[i] = (byte)i;
            bytes[33] = kind;
            bytes[37] = 1;
            bytes[41] = 2;
            if (kind == 0)
                bytes.AddRange(new byte[] {1,2,3,4,105,115,115,117,101,114,0});
            if (kind == 2)
                bytes.AddRange(new byte[] {10,1,2,3,4,115,101,114,118,101,114,0});
            return bytes.ToArray();
        }

        [Test]
        public void ManagedLicenseStructureMatchesNativeReference()
        {
            var wire = new List<byte> {1};
            var start = new int[3];
            var end = new int[3];
            byte[] kinds = {0,2,32};
            for (int i = 0; i < kinds.Length; ++i)
            {
                start[i] = wire.Count;
                wire.AddRange(Block(kinds[i]));
                end[i] = wire.Count;
            }
            var input = wire.ToArray();
            var parsed = Licenses.Parse(input);
            Assert.That(parsed.Ok, Is.True);
            var blocks = parsed.Value.Blocks;
            Assert.That(blocks.Count, Is.EqualTo(3));
            Assert.That(((IntermediateLicenseBlock)blocks[0]).Issuer, Is.EqualTo("issuer"));
            Assert.That(((ServerLicenseBlock)blocks[1]).Issuer, Is.EqualTo("server"));
            Assert.That(((ServerLicenseBlock)blocks[1]).LicenseType,
                Is.EqualTo(ServerLicenseType.Commercial));
            var epoch = DateTimeOffset.FromUnixTimeSeconds(0x50e22700L).UtcDateTime;
            for (int i = 0; i < blocks.Count; ++i)
            {
                Assert.That((byte)blocks[i].Type, Is.EqualTo(kinds[i]));
                Assert.That(blocks[i].NotValidBefore, Is.EqualTo(epoch.AddSeconds(1)));
                Assert.That(blocks[i].NotValidAfter, Is.EqualTo(epoch.AddSeconds(2)));
                CollectionAssert.AreEqual(input.AsSpan(start[i] + 1, 32).ToArray(), blocks[i].Key);
                var hash = SHA512.HashData(input.AsSpan(start[i] + 1, end[i] - start[i] - 1));
                CollectionAssert.AreEqual(hash.AsSpan(0, 32).ToArray(), blocks[i].Hash);
                var prefix = Licenses.Parse(input.AsSpan(0, end[i]));
                Assert.That(prefix.Ok, Is.True);
                Assert.That(prefix.Value.Blocks.Count, Is.EqualTo(i + 1));
            }
        }

        [Test]
        public void ManagedEmptyLicenseAndInvalidVersionReference()
        {
            var empty = Licenses.Parse(new byte[] {1});
            Assert.That(empty.Ok, Is.True);
            Assert.That(empty.Value.Blocks.Count, Is.Zero);
            Assert.That(Licenses.Parse(new byte[] {2}).Ok, Is.False);
            Assert.That(Licenses.Parse(Array.Empty<byte>()).Ok, Is.False);
        }

        [TestCase(3, 17, 0, 3)]
        [TestCase(3, 17, 1, 9)]
        [TestCase(3, 17, 2, 13)]
        [TestCase(3, 17, 3, 16)]
        [TestCase(3, 17, 4, 1)]
        [TestCase(255, 17, 0, 0)]
        [TestCase(255, 1, 10, 0)]
        public void ManagedChallengeArithmeticReference(int baseValue, int modulus, int level, int expected)
        {
            // Independent BouncyCastle expression used by the legacy solver.
            var x = Org.BouncyCastle.Math.BigInteger.ValueOf(baseValue);
            var n = Org.BouncyCastle.Math.BigInteger.ValueOf(modulus);
            var value = x.ModPow(Org.BouncyCastle.Math.BigInteger.Two.Pow(level), n);
            Assert.That(value.IntValue, Is.EqualTo(expected));
        }
    }
}
