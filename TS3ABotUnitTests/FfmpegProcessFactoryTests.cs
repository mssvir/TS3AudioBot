using NUnit.Framework;
using System;
using System.IO;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading;
using TS3AudioBot.Audio;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class FfmpegProcessFactoryTests
	{
		[TestCase(null, false)]
		[TestCase("managed", false)]
		[TestCase("native", true)]
		public void ExplicitServiceBackendSelection(string? value, bool native)
		{
			Assert.AreEqual(native ? FfmpegProcessMode.NativeCanary : FfmpegProcessMode.Managed,
				FfmpegProcessFactory.ParseConfiguredMode(value));
		}

		[TestCase("")]
		[TestCase("Native")]
		[TestCase("native ")]
		[TestCase("fallback")]
		public void InvalidServiceBackendSelectionFailsClosed(string value)
		{
			Assert.Throws<ArgumentException>(() => FfmpegProcessFactory.ParseConfiguredMode(value));
		}

		[TestCase(null, 32)]
		[TestCase("1", 1)]
		[TestCase("32", 32)]
		[TestCase("64", 64)]
		[TestCase("256", 256)]
		public void NativeSessionLimitAcceptsBoundedExplicitValues(string? value, int expected)
		{
			Assert.AreEqual((uint)expected, FfmpegProcessFactory.ParseSessionLimit(value));
		}

		[TestCase("")]
		[TestCase("0")]
		[TestCase("257")]
		[TestCase("-1")]
		[TestCase(" 64")]
		[TestCase("64 ")]
		[TestCase("+64")]
		[TestCase("4294967296")]
		public void NativeSessionLimitRejectsInvalidValues(string value)
		{
			Assert.Throws<ArgumentException>(() => FfmpegProcessFactory.ParseSessionLimit(value));
		}

		[Test]
		public void ManagedModeDoesNotEvaluateNativeFactory()
		{
			using var process = FfmpegProcessFactory.Create(FfmpegProcessMode.Managed,
				() => throw new AssertionException("Native factory must not run"));
			Assert.IsInstanceOf<ManagedFfmpegProcess>(process);
		}

		[Test]
		public void NativeOnlyRejectsUnavailableBackend()
		{
			Assert.Throws<InvalidOperationException>(() => FfmpegProcessFactory.Create(FfmpegProcessMode.NativeCanary));
		}

		[Test]
		public void ExplicitFallbackSelectsManagedOnlyWhenNativeIsUnavailable()
		{
			using var process = FfmpegProcessFactory.Create(FfmpegProcessMode.NativeCanaryWithManagedFallback);
			Assert.IsInstanceOf<ManagedFfmpegProcess>(process);
		}

		[TestCase(false)]
		[TestCase(true)]
		public void AvailableNativeBackendIsSelectedExactlyOnce(bool allowFallback)
		{
			var mode = allowFallback ? FfmpegProcessMode.NativeCanaryWithManagedFallback : FfmpegProcessMode.NativeCanary;
			using var candidate = new FakeProcess();
			int calls = 0;
			var selected = FfmpegProcessFactory.Create(mode, () => { calls++; return candidate; });
			Assert.AreSame(candidate, selected);
			Assert.AreEqual(1, calls);
		}

		[Test]
		public void NativeFactoryFailureDoesNotSilentlyFallBack()
		{
			var failure = new InvalidOperationException("Synthetic failure");
			var observed = Assert.Throws<InvalidOperationException>(() =>
				FfmpegProcessFactory.Create(FfmpegProcessMode.NativeCanaryWithManagedFallback, () => throw failure));
			Assert.AreSame(failure, observed);
		}

		[Test]
		[Timeout(10000)]
		public void ManagedAdapterPreservesRedirectedStreamsAndErrorLines()
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Linux))
				Assert.Ignore("Uses a local Linux shell fixture");
			using var received = new ManualResetEventSlim();
			using var process = FfmpegProcessFactory.Create(FfmpegProcessMode.Managed);
			process.Start("/bin/sh", new[] { "-c", "read line; echo \"$line\"; echo diagnostic >&2" }, line =>
			{
				if (line == "diagnostic")
					received.Set();
			});
			process.BeginErrorRead();
			var payload = System.Text.Encoding.UTF8.GetBytes("synthetic\n");
			process.Input.Write(payload, 0, payload.Length);
			process.Input.Flush();
			using var reader = new StreamReader(process.Output);
			Assert.AreEqual("synthetic\n", reader.ReadToEnd());
			Assert.IsTrue(received.Wait(TimeSpan.FromSeconds(3)));
			Assert.IsTrue(SpinWait.SpinUntil(() => process.HasExited, TimeSpan.FromSeconds(3)));
		}

		private sealed class FakeProcess : IFfmpegProcess
		{
			public bool HasExited => false;
			public Stream Input => Stream.Null;
			public Stream Output => Stream.Null;
			public void Start(string executable, IReadOnlyList<string> arguments, Action<string> onErrorLine) => throw new NotSupportedException();
			public void BeginErrorRead() => throw new NotSupportedException();
			public void Dispose() { }
		}
	}
}
