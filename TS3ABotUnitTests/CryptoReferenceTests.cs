// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Buffers.Binary;
using System.Security.Cryptography;
using Org.BouncyCastle.Crypto.Engines;
using Org.BouncyCastle.Crypto.Modes;
using Org.BouncyCastle.Crypto.Parameters;

namespace TS3ABotUnitTests
{
    // Independent synthetic known answers shared with ts_crypto_tests.cpp.
    // Reconstructs the TsCrypt.cs derivation and uses its BouncyCastle EAX
    // implementation, without modifying or depending on the legacy key cache.
    [TestFixture]
    public class CryptoReferenceTests
    {
        [TestCase(false, 2, 4660, 7u, 10,
            "01020304", "1234abcd22", "0795329d9b0dd48a",
            "3063288f18994c2664e44cfe01595ef0", "02a71fe9e14a575d6bd3f86b55e68249",
            "5d2bc9d4492d325b1234abcd22439a1328")]
        [TestCase(true, 6, 65535, 16909060u, 54,
            "1234", "ffff06", "0a2a589bac9c0d70",
            "1bbf6915946231e0c363fd716b256b85", "2afe7570ba37e59c18f125bf712c0cb1",
            "59deede50c97564bffff06c82d")]
        [TestCase(true, 4, 0, 4294967295u, 10,
            "", "000004", "0795329d9b0dd48a",
            "7cce8b72b776113b90e62459af0db273", "728522006b50200be38087c8767b473b",
            "e358597f64e38527000004")]
        [TestCase(false, 3, 0, 1u, 54,
            "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", "0000000023", "0a2a589bac9c0d70",
            "8813b85099a97e51177c8386c6ed1ef8", "7215d422b9291f1e6e74f9fdaefd9ff9",
            "b72e00dc3a37cc1f000000002393cd5bdc9c7af3bd0313e19a0a8bd4a8ce89d760ce7f163328d2e851ac111284")]
        public void ManagedEaxMatchesSessionWireReference(bool fromServer, int packetType,
            int packetId, uint generation, int betaLength, string payloadHex, string headerHex,
            string signatureHex, string keyHex, string nonceHex, string wireHex)
        {
            var iv = new byte[10 + betaLength];
            for (int i = 0; i < iv.Length; ++i)
            {
                var value = i < 10 ? i : 0xa0 + i - 10;
                iv[i] = (byte)(value ^ unchecked((byte)(0x55 + 3 * i)));
            }
            var hashInput = new byte[6 + iv.Length];
            hashInput[0] = fromServer ? (byte)0x30 : (byte)0x31;
            hashInput[1] = (byte)packetType;
            BinaryPrimitives.WriteUInt32BigEndian(hashInput.AsSpan(2), generation);
            iv.CopyTo(hashInput, 6);
            var digest = SHA256.HashData(hashInput);
            var key = digest.AsSpan(0, 16).ToArray();
            var nonce = digest.AsSpan(16, 16).ToArray();
            key[0] ^= (byte)(packetId >> 8);
            key[1] ^= unchecked((byte)packetId);
            CollectionAssert.AreEqual(Convert.FromHexString(signatureHex),
                SHA1.HashData(iv).AsSpan(0, 8).ToArray());
            CollectionAssert.AreEqual(Convert.FromHexString(keyHex), key);
            CollectionAssert.AreEqual(Convert.FromHexString(nonceHex), nonce);

            var header = Convert.FromHexString(headerHex);
            var payload = Convert.FromHexString(payloadHex);
            var expectedWire = Convert.FromHexString(wireHex);
            var eax = new EaxBlockCipher(new AesEngine());
            eax.Init(true, new AeadParameters(new KeyParameter(key), 64, nonce, header));
            var encoded = new byte[eax.GetOutputSize(payload.Length)];
            int written = eax.ProcessBytes(payload, 0, payload.Length, encoded, 0);
            written += eax.DoFinal(encoded, written);
            Assert.That(written, Is.EqualTo(payload.Length + 8));
            var wire = new byte[8 + header.Length + payload.Length];
            Array.Copy(encoded, written - 8, wire, 0, 8);
            Array.Copy(header, 0, wire, 8, header.Length);
            Array.Copy(encoded, 0, wire, 8 + header.Length, payload.Length);
            CollectionAssert.AreEqual(expectedWire, wire);

            // Decode independent known-answer wire in BouncyCastle order.
            var cipherAndTag = new byte[payload.Length + 8];
            Array.Copy(expectedWire, 8 + header.Length, cipherAndTag, 0, payload.Length);
            Array.Copy(expectedWire, 0, cipherAndTag, payload.Length, 8);
            eax.Init(false, new AeadParameters(new KeyParameter(key), 64, nonce, header));
            // Allocate at least one byte for the empty-plaintext case.
            var decoded = new byte[Math.Max(1, eax.GetOutputSize(cipherAndTag.Length))];
            int length = eax.ProcessBytes(cipherAndTag, 0, cipherAndTag.Length, decoded, 0);
            length += eax.DoFinal(decoded, length);
            Assert.That(length, Is.EqualTo(payload.Length));
            CollectionAssert.AreEqual(payload, decoded.AsSpan(0, length).ToArray());
        }
    }
}
