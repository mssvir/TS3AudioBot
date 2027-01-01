// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Licensed under the Open Software License v. 3.0.

using NUnit.Framework;
using System;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot.ResourceFactories;

namespace TS3ABotUnitTests
{
	[TestFixture]
	[Platform("Linux")]
	public class ProviderProcessWaitTests
	{
		// A directly launched local child, no shell, provider or network.
		private static async Task WithChild(Func<Process, Task> action)
		{
			using var child = Process.Start(new ProcessStartInfo
			{
				FileName = "/bin/cat",
				UseShellExecute = false,
				RedirectStandardInput = true,
				RedirectStandardOutput = true,
			}) ?? throw new InvalidOperationException("Could not start fixture");
			try { await action(child); }
			finally
			{
				try { child.StandardInput.Close(); }
				finally
				{
					if (!child.WaitForExit(2000))
					{
						try { child.Kill(); }
						catch (InvalidOperationException) when (child.HasExited) { }
						Assert.IsTrue(child.WaitForExit(2000), "Fixture child did not exit");
					}
				}
			}
		}

		[Test]
		public Task DeadlineIsNotExitOrCleanup() => WithChild(async child =>
		{
			Assert.IsFalse(await YoutubeDlHelper.WaitForProcessExitAsync(child, TimeSpan.Zero));
			Assert.IsFalse(child.HasExited);
			child.StandardInput.Close();
			Assert.IsTrue(await YoutubeDlHelper.WaitForProcessExitAsync(child, TimeSpan.FromSeconds(3)));
		});

		[Test]
		public Task AlreadyExitedChildIsObserved() => WithChild(async child =>
		{
			child.StandardInput.Close();
			Assert.IsTrue(child.WaitForExit(2000));
			Assert.IsTrue(await YoutubeDlHelper.WaitForProcessExitAsync(child, TimeSpan.Zero));
		});

		[TestCase(false)]
		[TestCase(true)]
		public Task CancellationIsPropagatedWithoutKillingChild(bool preCancelled) => WithChild(async child =>
		{
			using var cancellation = new CancellationTokenSource();
			if (preCancelled) cancellation.Cancel();
			var waiting = YoutubeDlHelper.WaitForProcessExitAsync(child, TimeSpan.FromSeconds(3), cancellation.Token);
			if (!preCancelled)
			{
				Assert.IsFalse(waiting.IsCompleted);
				cancellation.Cancel();
			}
			var failure = Assert.CatchAsync<OperationCanceledException>(async () => await waiting);
			Assert.AreEqual(cancellation.Token, failure.CancellationToken);
			Assert.IsFalse(child.HasExited);
			child.StandardInput.Close();
			Assert.IsTrue(await YoutubeDlHelper.WaitForProcessExitAsync(child, TimeSpan.FromSeconds(3)));
		});

		[Test]
		public Task LegacyWaitStillReturnsOnDeadline() => WithChild(async child =>
		{
			await YoutubeDlHelper.WaitForExitAsync(child, TimeSpan.Zero);
			Assert.IsFalse(child.HasExited);
		});

		[Test]
		public Task LegacyWaitPropagatesCancellation() => WithChild(async child =>
		{
			using var cancellation = new CancellationTokenSource();
			var waiting = YoutubeDlHelper.WaitForExitAsync(child, TimeSpan.FromSeconds(3), cancellation.Token);
			cancellation.Cancel();
			Assert.CatchAsync<OperationCanceledException>(async () => await waiting);
			Assert.IsFalse(child.HasExited);
		});
	}
}
