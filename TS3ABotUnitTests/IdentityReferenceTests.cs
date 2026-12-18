// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using TSLib;
using TSLib.Full;

namespace TS3ABotUnitTests
{
    // Same independently calculated public scalar-one fixtures as
    // native/tests/ts_identity_tests.cpp. Never use a customer identity.
    [TestFixture]
    public class IdentityReferenceTests
    {
        private const string PrivateText = "MAoDAgbAAgEgAgEB";
        private const string PublicText =
            "MEsDAgcAAgEgAiBrF9Hy4SxCR/i85uVjpEDydwN9gS3rM6D0oTlF2JjClgIgT+NC4v4af5uO5+tKfA+eFivOM1drMV7Oy7ZAaDe/UfU=";
        private const string CombinedText =
            "ME4DAgeAAgEgAiBrF9Hy4SxCR/i85uVjpEDydwN9gS3rM6D0oTlF2JjClgIgT+NC4v4af5uO5+tKfA+eFivOM1drMV7Oy7ZAaDe/UfUCAQE=";
        private const string OfficialText =
            "18446744073709551615V128v149gXB2FNGRXvtm/aLMPbsIBNUlzaxsICVZEY18VcnBOV0V5WwRhVRd4UnEBDGFddAJ4WSUJUn0GZhN+cQRHBFFSUEx/VE9FLwcgSgB3WUF6KQRXEHoyAnhIVGlxBHRTHFVmVUNBUUU9";

        [TestCase(0, 42ul, 12ul, 42ul, 42ul)]
        [TestCase(1, 12ul, 42ul, 12ul, 42ul)]
        [TestCase(2, 1ul, 2ul, ulong.MaxValue, ulong.MaxValue)]
        public void ManagedIdentityMatchesNativeReferenceText(int form, ulong valid, ulong last,
            ulong expectedValid, ulong expectedLast)
        {
            var text = form == 0 ? PrivateText : form == 1 ? CombinedText : OfficialText;
            var loaded = TsCrypt.LoadIdentityDynamic(text, valid, last);
            Assert.That(loaded.Ok, Is.True, "Reference identity must import");
            var identity = loaded.Value;
            Assert.That(identity.PublicKeyString, Is.EqualTo(PublicText));
            Assert.That(identity.PrivateKeyString, Is.EqualTo(PrivateText));
            Assert.That(identity.PublicAndPrivateKeyString, Is.EqualTo(CombinedText));
            Assert.That(identity.ClientUid, Is.EqualTo((Uid)"6Gj4WmRDl6pf8IWg27Gh0E2Wq2Q="));
            Assert.That(identity.ValidKeyOffset, Is.EqualTo(expectedValid));
            Assert.That(identity.LastCheckedKeyOffset, Is.EqualTo(expectedLast));
        }

        [TestCase(0ul, 4)]
        [TestCase(1ul, 1)]
        [TestCase(2ul, 0)]
        [TestCase(9ul, 5)]
        [TestCase(56ul, 6)]
        [TestCase(184ul, 9)]
        [TestCase(ulong.MaxValue, 1)]
        public void ManagedSecurityLevelMatchesNativeReference(ulong offset, int score)
        {
            var loaded = TsCrypt.LoadIdentity(PrivateText, offset);
            Assert.That(loaded.Ok, Is.True);
            Assert.That(TsCrypt.GetSecurityLevel(loaded.Value), Is.EqualTo(score));
        }
    }
}
