using NUnit.Framework;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Hosting.Server;
using Microsoft.AspNetCore.Hosting.Server.Features;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using System.Threading.Tasks;
using TS3AudioBot.Web;
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Linq;
using System.Threading;
using TS3AudioBot.Audio;
using TS3AudioBot;
using TS3AudioBot.Config;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public class FfmpegProducerStreamTests
	{
		[Test]
		public void ReadRespectsDestinationOffset()
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			producer.AudioStart("synthetic").GetAwaiter().GetResult();
			var buffer = new byte[] { 9, 9, 9, 9, 9, 9 };
			Assert.AreEqual(2, producer.Read(buffer, 2, 2, out _));
			CollectionAssert.AreEqual(new byte[] { 9, 9, 1, 2, 9, 9 }, buffer);
		}

		[Test]
		[Timeout(5000)]
		public void IcyReaderStartsOnlyAfterProcessAndDisposesOnce()
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			using var input = new MemoryStream(new byte[] { 10, 20, 30, 40, 0 });
			var result = producer.StartIcyStream("synthetic", input, 4);
			Assert.IsTrue(result.Ok);
			Assert.IsTrue(process.InputEnded.Wait(TimeSpan.FromSeconds(2)), "ICY reader did not finish");
			CollectionAssert.AreEqual(new byte[] { 10, 20, 30, 40 }, process.Written.ToArray());
			producer.AudioStop();
			Assert.AreEqual(1, process.DisposeCalls);
		}

		[Test]
		public void InvalidIcyIntervalDoesNotStartProcess()
		{
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => throw new AssertionException("Must not start process"));
			var input = new MemoryStream();
			var result = producer.StartIcyStream("synthetic", input, 0);
			Assert.IsFalse(result.Ok);
			Assert.IsFalse(input.CanRead);
		}

		[Test]
		[Timeout(5000)]
		public void FragmentedIcyMetadataDoesNotOverwriteEarlierBytes()
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			var metadata = new byte[32];
			var title = Encoding.UTF8.GetBytes("StreamTitle='Synthetic';");
			Array.Copy(title, metadata, title.Length);
			var fixture = new byte[] { 10, 20, 30, 40, 2 }.Concat(metadata)
				.Concat(new byte[] { 50, 60, 70, 80, 0 }).ToArray();
			using var input = new FragmentedStream(fixture);
			string observed = null;
			producer.OnSongUpdated += (_, e) => observed = e.Title;
			Assert.IsTrue(producer.StartIcyStream("synthetic", input, 4).Ok);
			Assert.IsTrue(process.InputEnded.Wait(TimeSpan.FromSeconds(2)));
			Assert.AreEqual("Synthetic", observed);
			CollectionAssert.AreEqual(new byte[] { 10, 20, 30, 40, 50, 60, 70, 80 }, process.Written.ToArray());
		}

		[Test]
		public void HlsCompletionDoesNotReconnectEvenWhenDurationExceedsOutput()
		{
			using var process = new FixtureProcess();
			int starts = 0, endings = 0;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () =>
			{
				starts++;
				return process;
			});
			producer.OnSongEnd += (sender, args) => endings++;
			producer.AudioStart("https://example.invalid/fixture.m3u8").GetAwaiter().GetResult();
			var args = process.Arguments.ToList();
			Assert.AreEqual("0", args[args.IndexOf("-live_start_index") + 1]);
			Assert.Greater(args.IndexOf("-ss"), args.IndexOf("-i"));
			var buffer = new byte[8];
			Assert.AreEqual(4, producer.Read(buffer, 0, buffer.Length, out _));
			process.Exited = true;
			Assert.AreEqual(0, producer.Read(buffer, 0, buffer.Length, out _));
			Assert.AreEqual(1, starts);
			Assert.AreEqual(1, endings);
		}

		[TestCase(2, 2)]
		[TestCase(8, 4)]
		[Timeout(5000)]
		public void IcyReadFaultRetiresFrameInsteadOfGuessingAudioBoundary(int faultOffset, int audioBytes)
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			var metadata = new byte[32];
			var title = Encoding.UTF8.GetBytes("StreamTitle='Synthetic';");
			Array.Copy(title, metadata, title.Length);
			var fixture = new byte[] { 10, 20, 30, 40, 2 }.Concat(metadata)
				.Concat(new byte[] { 50, 60, 70, 80, 0 }).ToArray();
			using var input = new FaultAfterBytesStream(fixture, faultOffset);
			int updates = 0;
			producer.OnSongUpdated += (_, e) => Interlocked.Increment(ref updates);
			Assert.IsTrue(producer.StartIcyStream("synthetic", input, 4).Ok);
			Assert.IsTrue(process.Closed.Wait(TimeSpan.FromSeconds(2)), "Faulted reader did not retire");
			Assert.AreEqual(0, input.ReadsAfterFault, "Reader must never attempt a guessed frame boundary");
			Assert.AreEqual(0, Volatile.Read(ref updates));
			CollectionAssert.AreEqual(fixture.Take(audioBytes).ToArray(), process.Written.ToArray());
			producer.AudioStop();
			Assert.AreEqual(1, process.DisposeCalls);
		}

		[Test]
		[Timeout(5000)]
		public void IcyMetadataSubscriberFailureDoesNotCorruptFollowingAudio()
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			var metadata = new byte[32];
			var title = Encoding.UTF8.GetBytes("StreamTitle='Synthetic';");
			Array.Copy(title, metadata, title.Length);
			var fixture = new byte[] { 10, 20, 30, 40, 2 }.Concat(metadata)
				.Concat(new byte[] { 50, 60, 70, 80, 0 }).ToArray();
			using var input = new FragmentedStream(fixture);
			producer.OnSongUpdated += (_, e) => throw new InvalidOperationException("fixture callback");
			Assert.IsTrue(producer.StartIcyStream("synthetic", input, 4).Ok);
			Assert.IsTrue(process.InputEnded.Wait(TimeSpan.FromSeconds(2)));
			CollectionAssert.AreEqual(new byte[] { 10, 20, 30, 40, 50, 60, 70, 80 }, process.Written.ToArray());
			producer.AudioStop();
			Assert.AreEqual(1, process.DisposeCalls);
		}


		[Test]
		public async Task IcyHttpReconnectReplacesTruncatedMetadataGeneration()
		{
			using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
			using var first = new FixtureProcess();
			using var second = new FixtureProcess();
			int requests = 0, starts = 0, metadataHeaders = 0;
			var meta = new byte[32];
			var title = Encoding.UTF8.GetBytes("StreamTitle='Recovered';");
			Array.Copy(title, meta, title.Length);
			var truncated = new byte[] { 10, 20, 30, 40, 2, 65, 66 };
			var recovered = new byte[] { 50, 60, 70, 80, 2 }.Concat(meta)
				.Concat(new byte[] { 90, 91, 92, 93, 0 }).ToArray();
			using var host = WebServer.CreateListenerBuilder(new[] { "http://127.0.0.1" }, 0)
				.Configure(app => app.Run(async ctx =>
				{
					if (ctx.Request.Headers["Icy-MetaData"] == "1")
						Interlocked.Increment(ref metadataHeaders);
					int n = Interlocked.Increment(ref requests);
					var body = n == 1 ? truncated : recovered;
					ctx.Response.Headers["icy-metaint"] = "4";
					ctx.Response.ContentLength = body.Length;
					await ctx.Response.Body.WriteAsync(body, 0, body.Length, ctx.RequestAborted);
				})).Build();
			try
			{
				await host.StartAsync(timeout.Token);
				var addresses = host.Services.GetRequiredService<IServer>().Features.Get<IServerAddressesFeature>();
				var uri = new Uri(addresses.Addresses.Single());
				Assert.AreEqual("127.0.0.1", uri.Host);
				using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
					() => Interlocked.Increment(ref starts) == 1 ? first : second);
				string observed = null;
				int updates = 0, endings = 0;
				producer.OnSongUpdated += (_, e) => { observed = e.Title; Interlocked.Increment(ref updates); };
				producer.OnSongEnd += (_, e) => Interlocked.Increment(ref endings);
				Assert.IsTrue((await producer.StartForPlayer(uri.AbsoluteUri, null, true).WaitAsync(timeout.Token)).Ok);
				Assert.IsTrue(first.Closed.Wait(TimeSpan.FromSeconds(3)));
				Assert.AreEqual(0, Volatile.Read(ref updates));
				CollectionAssert.AreEqual(new byte[] { 10, 20, 30, 40 }, first.Written.ToArray());
				var pcm = new byte[8];
				Assert.AreEqual(4, producer.Read(pcm, 0, pcm.Length, out _));
				Assert.AreEqual(0, await Task.Run(() => producer.Read(pcm, 0, pcm.Length, out _)).WaitAsync(timeout.Token));
				Assert.IsTrue(second.InputEnded.Wait(TimeSpan.FromSeconds(3)));
				Assert.AreEqual(2, Volatile.Read(ref requests));
				Assert.AreEqual(2, Volatile.Read(ref metadataHeaders));
				Assert.AreEqual(2, Volatile.Read(ref starts));
				Assert.AreEqual(1, Volatile.Read(ref updates));
				Assert.AreEqual("Recovered", observed);
				Assert.AreEqual(0, Volatile.Read(ref endings));
				CollectionAssert.AreEqual(new byte[] { 50, 60, 70, 80, 90, 91, 92, 93 }, second.Written.ToArray());
				producer.AudioStop();
				Assert.AreEqual(1, first.DisposeCalls);
				Assert.AreEqual(1, second.DisposeCalls);
			}
			finally
			{
				using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(5));
				await host.StopAsync(stop.Token);
			}
		}

		[Test]
		public async Task StopDuringIcyHttpHeadersPreventsStaleProcessPublication()
		{
			using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
			var requested = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			var release = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			int starts = 0;
			using var host = WebServer.CreateListenerBuilder(new[] { "http://127.0.0.1" }, 0)
				.Configure(app => app.Run(async ctx =>
				{
					requested.TrySetResult(true);
					await release.Task.WaitAsync(ctx.RequestAborted);
					ctx.Response.Headers["icy-metaint"] = "4";
					ctx.Response.ContentLength = 5;
					await ctx.Response.Body.WriteAsync(new byte[] { 1, 2, 3, 4, 0 }, 0, 5, ctx.RequestAborted);
				})).Build();
			try
			{
				await host.StartAsync(timeout.Token);
				var addresses = host.Services.GetRequiredService<IServer>().Features.Get<IServerAddressesFeature>();
				var uri = new Uri(addresses.Addresses.Single());
				Assert.AreEqual("127.0.0.1", uri.Host);
				using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () =>
				{
					Interlocked.Increment(ref starts);
					return new FixtureProcess();
				});
				var pending = producer.StartForPlayer(uri.AbsoluteUri, null, true);
				await requested.Task.WaitAsync(timeout.Token);
				producer.AudioStop();
				release.TrySetResult(true);
				Assert.IsFalse((await pending.WaitAsync(timeout.Token)).Ok);
				Assert.AreEqual(0, Volatile.Read(ref starts));
				Assert.IsNull(producer.Position);
			}
			finally
			{
				release.TrySetResult(true);
				using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(5));
				await host.StopAsync(stop.Token);
			}
		}

		[Test]
		public Task IcyPendingStopCancelsTransport() => SupersededIcyHeadersCancelTransportBeforeServerRelease(false);

		[Test]
		public Task IcyPendingReplacementCancelsTransport() => SupersededIcyHeadersCancelTransportBeforeServerRelease(true);

		private async Task SupersededIcyHeadersCancelTransportBeforeServerRelease(bool replace)
		{
			// Kestrel's RequestAborted is not guaranteed to observe a disconnected
			// peer while the handler is neither reading nor writing. Observe the
			// actual HTTP/1.1 TCP transport instead, before any response exists.
			using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
			var listener = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, 0);
			listener.Start(1);
			int starts = 0;
			try
			{
				var endpoint = (System.Net.IPEndPoint)listener.LocalEndpoint;
				using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () =>
				{
					Interlocked.Increment(ref starts);
					return new FixtureProcess();
				});
				var pending = producer.StartForPlayer("http://127.0.0.1:" + endpoint.Port + "/icy", null, true);
				using var client = await listener.AcceptTcpClientAsync(timeout.Token);
				using var stream = client.GetStream();
				var buffer = new byte[512];
				using var headers = new MemoryStream();
				string request;
				do
				{
					int n = await stream.ReadAsync(buffer, 0, buffer.Length, timeout.Token);
					Assert.Greater(n, 0, "peer disconnected before sending request headers");
					headers.Write(buffer, 0, n);
					Assert.LessOrEqual(headers.Length, 16384);
					request = Encoding.ASCII.GetString(headers.ToArray());
				} while (!request.Contains("\r\n\r\n"));
				StringAssert.Contains("GET /icy HTTP/1.1", request);
				StringAssert.Contains("icy-metadata: 1", request.ToLowerInvariant());
				if (replace) Assert.IsTrue((await producer.StartForPlayer("synthetic", null, false)).Ok);
				else producer.AudioStop();
				using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(3));
				Assert.IsFalse((await pending.WaitAsync(deadline.Token)).Ok);
				try
				{
					Assert.AreEqual(0, await stream.ReadAsync(buffer, 0, buffer.Length, deadline.Token),
						"canceled request must close its actual TCP connection before response");
				}
				catch (IOException ex) when (ex.InnerException is System.Net.Sockets.SocketException socket &&
					(socket.SocketErrorCode == System.Net.Sockets.SocketError.ConnectionReset ||
					 socket.SocketErrorCode == System.Net.Sockets.SocketError.ConnectionAborted))
				{
					// The peer may terminate by reset rather than orderly EOF.
				}
				Assert.AreEqual(replace ? 1 : 0, Volatile.Read(ref starts));
				if (replace) Assert.AreEqual(4, producer.Read(new byte[4], 0, 4, out _));
				else Assert.IsNull(producer.Position);
			}
			finally { listener.Stop(); }
		}

		[Test]
		[Timeout(10000)]
		public void CleanIcyEofDrainsActualChildOutputBeforeRetirement()
		{
			// Real OS pipe/child, not an actual audio decoder. No network or media.
			using var process = new CatPipeProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			var wire = new byte[] { 10, 20, 30, 40, 0, 50, 60, 70, 80, 0 };
			var owner = new CountingOwner();
			Assert.IsTrue(producer.StartIcyStream("synthetic", new MemoryStream(wire), 4, owner).Ok);
			Assert.IsTrue(SpinWait.SpinUntil(() => owner.Calls == 1, TimeSpan.FromSeconds(3)));
			Assert.AreEqual(0, process.DisposeCalls, "clean EOF must not dispose stdout");
			var pcm = new byte[8];
			int count = 0;
			while (count < pcm.Length)
			{
				int read = producer.Read(pcm, count, pcm.Length - count, out _);
				Assert.Greater(read, 0, "tail bytes lost before retirement");
				count += read;
			}
			CollectionAssert.AreEqual(new byte[] { 10, 20, 30, 40, 50, 60, 70, 80 }, pcm);
			Assert.IsTrue(SpinWait.SpinUntil(() => process.HasExited, TimeSpan.FromSeconds(3)));
			producer.AudioStop();
			Assert.AreEqual(1, process.DisposeCalls);
			Assert.AreEqual(1, owner.Calls);
		}

		[Test]
		[Timeout(5000)]
		public void PartialAudioEofStillRetiresInsteadOfDraining()
		{
			using var process = new FixtureProcess();
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () => process);
			var owner = new CountingOwner();
			Assert.IsTrue(producer.StartIcyStream("synthetic", new MemoryStream(new byte[] { 1, 2 }), 4, owner).Ok);
			Assert.IsTrue(process.Closed.Wait(TimeSpan.FromSeconds(2)));
			Assert.IsTrue(SpinWait.SpinUntil(() => owner.Calls == 1, TimeSpan.FromSeconds(2)));
			Assert.IsFalse(process.InputEnded.IsSet);
			producer.AudioStop();
			Assert.AreEqual(1, process.DisposeCalls);
			Assert.AreEqual(1, owner.Calls);
		}

		[Test]
		public async Task SeekReplacesProcessAndPreservesExplicitOffset()
		{
			var first = new FixtureProcess();
			var second = new FixtureProcess();
			int starts = 0;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => ++starts == 1 ? first : second);
			Assert.IsTrue((await producer.StartForPlayer("synthetic", null, false)).Ok);
			Assert.Throws<ArgumentOutOfRangeException>(() => producer.Seek(TimeSpan.FromTicks(-1)));
			Assert.AreEqual(1, starts);
			Assert.AreEqual(0, first.DisposeCalls);
			var offset = TimeSpan.FromSeconds(7);
			await producer.Seek(offset);
			Assert.AreEqual(2, starts);
			Assert.AreEqual(1, first.DisposeCalls);
			CollectionAssert.AreEqual(FfmpegArguments.ForUrl("synthetic", offset), second.Arguments);
			Assert.AreEqual(offset, producer.Position);
			Assert.AreEqual(4, producer.Read(new byte[4], 0, 4, out _));
			producer.AudioStop();
			producer.AudioStop();
			Assert.IsNull(producer.Position);
			Assert.AreEqual(1, second.DisposeCalls);
		}

		[TestCase(false)]
		[TestCase(true)]
		public async Task InFlightOldReadCannotPublishAfterStopOrSeek(bool seek)
		{
			using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			using var entered = new ManualResetEventSlim();
			using var release = new ManualResetEventSlim();
			var old = new FixtureProcess(new GatedReadStream(entered, release));
			var fresh = new FixtureProcess();
			int starts = 0, endings = 0;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => ++starts == 1 ? old : fresh);
			producer.OnSongEnd += (_, e) => Interlocked.Increment(ref endings);
			Assert.IsTrue((await producer.StartForPlayer("synthetic", null, false)).Ok);
			var pendingRead = Task.Run(() => producer.Read(new byte[4], 0, 4, out _));
			try
			{
				Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(3)), "old read did not enter");
				if (seek) await producer.Seek(TimeSpan.FromSeconds(9));
				else producer.AudioStop();
				Assert.AreEqual(1, old.DisposeCalls);
				release.Set();
				Assert.AreEqual(0, await pendingRead.WaitAsync(deadline.Token), "stale PCM count escaped");
				Assert.AreEqual(0, Volatile.Read(ref endings));
				if (seek)
				{
					Assert.AreEqual(TimeSpan.FromSeconds(9), producer.Position);
					Assert.AreEqual(4, producer.Read(new byte[4], 0, 4, out _));
					Assert.AreEqual(0, fresh.DisposeCalls);
				}
				else
				{
					Assert.IsNull(producer.Position);
					Assert.AreEqual(0, producer.Read(new byte[4], 0, 4, out _));
				}
				producer.AudioStop();
				Assert.AreEqual(seek ? 1 : 0, fresh.DisposeCalls);
			}
			finally { release.Set(); await pendingRead.WaitAsync(deadline.Token); }
		}

		[TestCase(false)]
		[TestCase(true)]
		public async Task DelayedProcessStartCannotPublishAfterStopOrReplacement(bool replace)
		{
			using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			using var entered = new ManualResetEventSlim();
			using var release = new ManualResetEventSlim();
			var old = new FixtureProcess(beforeStart: () =>
			{
				entered.Set();
				if (!release.Wait(TimeSpan.FromSeconds(5))) throw new TimeoutException("fixture start gate");
			});
			var fresh = new FixtureProcess();
			int starts = 0;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => Interlocked.Increment(ref starts) == 1 ? old : fresh);
			var pending = Task.Run(() => producer.StartForPlayer("old", null, false));
			try
			{
				Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(3)), "old start did not enter");
				if (replace) Assert.IsTrue((await producer.StartForPlayer("fresh", TimeSpan.FromSeconds(3), false)).Ok);
				else producer.AudioStop();
				release.Set();
				Assert.IsFalse((await pending.WaitAsync(deadline.Token)).Ok);
				Assert.AreEqual(1, old.DisposeCalls);
				Assert.AreEqual(replace ? 2 : 1, starts);
				if (replace)
				{
					Assert.AreEqual(TimeSpan.FromSeconds(3), producer.Position);
					Assert.AreEqual(4, producer.Read(new byte[4], 0, 4, out _));
					Assert.AreEqual(0, fresh.DisposeCalls);
				}
				else Assert.IsNull(producer.Position);
				producer.AudioStop();
				Assert.AreEqual(replace ? 1 : 0, fresh.DisposeCalls);
			}
			finally { release.Set(); await pending.WaitAsync(deadline.Token); }
		}

		[Test]
		public async Task NaturalEofEventIsInvalidatedByReplacement()
		{
			var old = new FixtureProcess();
			var fresh = new FixtureProcess();
			int starts = 0, endings = 0;
			EventArgs ended = null;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => ++starts == 1 ? old : fresh);
			producer.OnSongEnd += (_, e) => { ended = e; endings++; };
			Assert.IsTrue((await producer.StartForPlayer("fixture.m3u8", null, false)).Ok);
			Assert.AreEqual(4, producer.Read(new byte[4], 0, 4, out _));
			old.Exited = true;
			Assert.AreEqual(0, producer.Read(new byte[4], 0, 4, out _));
			Assert.AreEqual(1, endings);
			Assert.AreEqual(1, old.DisposeCalls);
			Assert.IsNotNull(ended);
			Assert.IsTrue(producer.IsCurrentEvent(ended));
			Assert.IsTrue((await producer.StartForPlayer("fresh", null, false)).Ok);
			Assert.IsFalse(producer.IsCurrentEvent(ended));
			Assert.AreEqual(4, producer.Read(new byte[4], 0, 4, out _));
			producer.AudioStop();
			Assert.AreEqual(1, endings);
			Assert.AreEqual(1, fresh.DisposeCalls);
		}

		[Test]
		[Timeout(5000)]
		public void IcyMetadataEventIsInvalidatedByReplacement()
		{
			var old = new FixtureProcess();
			var fresh = new FixtureProcess();
			int starts = 0;
			SongInfoChanged observed = null;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => ++starts == 1 ? old : fresh);
			producer.OnSongUpdated += (_, e) => observed = e;
			var metadata = new byte[32];
			var title = Encoding.UTF8.GetBytes("StreamTitle='Old';");
			Array.Copy(title, metadata, title.Length);
			var wire = new byte[] { 1, 2, 3, 4, 2 }.Concat(metadata).ToArray();
			Assert.IsTrue(producer.StartIcyStream("synthetic", new MemoryStream(wire), 4).Ok);
			Assert.IsTrue(old.InputEnded.Wait(TimeSpan.FromSeconds(2)));
			Assert.IsNotNull(observed);
			Assert.AreEqual("Old", observed.Title);
			Assert.IsTrue(producer.IsCurrentEvent(observed));
			Assert.IsTrue(producer.StartForPlayer("fresh", null, false).GetAwaiter().GetResult().Ok);
			Assert.IsFalse(producer.IsCurrentEvent(observed));
			Assert.AreEqual(1, old.DisposeCalls);
			producer.AudioStop();
			Assert.AreEqual(1, fresh.DisposeCalls);
		}

		[Test]
		public void SeekWithoutSourceReportsFailureAndDoesNotStartProcess()
		{
			int starts = 0;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => { starts++; return new FixtureProcess(); });
			Assert.Throws<AudioBotException>(() => producer.Seek(TimeSpan.Zero));
			Assert.AreEqual(0, starts);
			Assert.IsNull(producer.Position);
		}

		[Test]
		[Timeout(5000)]
		public void IcySeekReportsFailureWithoutRetiringCurrentStream()
		{
			var process = new FixtureProcess();
			int starts = 0, endings = 0;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => { starts++; return process; });
			producer.OnSongEnd += (_, e) => endings++;
			Assert.IsTrue(producer.StartIcyStream("synthetic", new MemoryStream(new byte[] { 1, 2, 3, 4, 0 }), 4).Ok);
			Assert.IsTrue(process.InputEnded.Wait(TimeSpan.FromSeconds(2)));
			Assert.Throws<AudioBotException>(() => producer.Seek(TimeSpan.FromSeconds(1)));
			Assert.AreEqual(1, starts);
			Assert.AreEqual(0, process.DisposeCalls);
			Assert.AreEqual(0, endings);
			Assert.AreEqual(4, producer.Read(new byte[4], 0, 4, out _));
			producer.AudioStop();
			Assert.AreEqual(1, process.DisposeCalls);
		}

		[TestCase(false)]
		[TestCase(true)]
		public async Task FailedSeekRetiresOnlyItsOwnGenerationAndReportsSafeError(bool factoryThrows)
		{
			var old = new FixtureProcess();
			var failed = new FixtureProcess(beforeStart: () => throw new IOException("synthetic private path"));
			var fresh = new FixtureProcess();
			int starts = 0, endings = 0;
			EventArgs ended = null;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default, () =>
			{
				switch (++starts)
				{
				case 1: return old;
				case 2: if (factoryThrows) throw new IOException("synthetic private path"); return failed;
				default: return fresh;
				}
			});
			producer.OnSongEnd += (_, e) => { endings++; ended = e; };
			Assert.IsTrue((await producer.StartForPlayer("synthetic", null, false)).Ok);
			var error = Assert.Throws<AudioBotException>(() => producer.Seek(TimeSpan.FromSeconds(3)));
			Assert.AreEqual("Unable to seek audio source.", error.Message);
			Assert.AreEqual(1, old.DisposeCalls);
			Assert.AreEqual(factoryThrows ? 0 : 1, failed.DisposeCalls);
			Assert.IsNull(producer.Position);
			Assert.AreEqual(1, endings);
			Assert.IsTrue(producer.IsCurrentEvent(ended));
			Assert.IsTrue((await producer.StartForPlayer("replacement", null, false)).Ok);
			Assert.IsFalse(producer.IsCurrentEvent(ended));
			Assert.AreEqual(4, producer.Read(new byte[4], 0, 4, out _));
			Assert.AreEqual(0, fresh.DisposeCalls);
			producer.AudioStop();
			Assert.AreEqual(1, fresh.DisposeCalls);
		}

		[Test]
		public async Task SupersededFailedSeekCannotEndReplacement()
		{
			using var entered = new ManualResetEventSlim();
			using var release = new ManualResetEventSlim();
			using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			var old = new FixtureProcess();
			var failed = new FixtureProcess(beforeStart: () =>
			{
				entered.Set();
				if (!release.Wait(TimeSpan.FromSeconds(5))) throw new TimeoutException("fixture gate");
				throw new IOException("synthetic seek failure");
			});
			var fresh = new FixtureProcess();
			int starts = 0, endings = 0;
			using var producer = new FfmpegProducer(new ConfToolsFfmpeg(), null, default,
				() => Interlocked.Increment(ref starts) == 1 ? old : starts == 2 ? failed : fresh);
			producer.OnSongEnd += (_, e) => Interlocked.Increment(ref endings);
			Assert.IsTrue((await producer.StartForPlayer("old", null, false)).Ok);
			var pending = Task.Run(() => Assert.Throws<AudioBotException>(() => producer.Seek(TimeSpan.FromSeconds(1))));
			try
			{
				Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(3)));
				Assert.IsTrue((await producer.StartForPlayer("fresh", TimeSpan.FromSeconds(4), false)).Ok);
				release.Set();
				await pending.WaitAsync(deadline.Token);
				Assert.AreEqual(0, Volatile.Read(ref endings));
				Assert.AreEqual(1, old.DisposeCalls);
				Assert.AreEqual(1, failed.DisposeCalls);
				Assert.AreEqual(0, fresh.DisposeCalls);
				Assert.AreEqual(TimeSpan.FromSeconds(4), producer.Position);
				Assert.AreEqual(4, producer.Read(new byte[4], 0, 4, out _));
				producer.AudioStop();
				Assert.AreEqual(1, fresh.DisposeCalls);
			}
			finally { release.Set(); await pending.WaitAsync(deadline.Token); }
		}

		private sealed class GatedReadStream : MemoryStream
		{
			private readonly ManualResetEventSlim entered, release;
			public GatedReadStream(ManualResetEventSlim entered, ManualResetEventSlim release)
				: base(new byte[] { 7, 7, 7, 7 })
			{
				this.entered = entered;
				this.release = release;
			}
			public override int Read(byte[] buffer, int offset, int count)
			{
				entered.Set();
				if (!release.Wait(TimeSpan.FromSeconds(5))) throw new TimeoutException("fixture read gate");
				return base.Read(buffer, offset, count);
			}
		}

		private sealed class CountingOwner : IDisposable
		{
			private int calls;
			public int Calls => Volatile.Read(ref calls);
			public void Dispose() => Interlocked.Increment(ref calls);
		}

		private sealed class ObservedInput : MemoryStream
		{
			private readonly ManualResetEventSlim ended;
			public ObservedInput(ManualResetEventSlim ended) => this.ended = ended;
			protected override void Dispose(bool disposing)
			{
				base.Dispose(disposing);
				if (disposing) ended.Set();
			}
		}

		private sealed class CatPipeProcess : IFfmpegProcess
		{
			private readonly ManagedFfmpegProcess child = new ManagedFfmpegProcess();
			private int disposed;
			public int DisposeCalls => Volatile.Read(ref disposed);
			public bool HasExited => child.HasExited;
			public Stream Input => child.Input;
			public Stream Output => child.Output;
			public void Start(string executable, IReadOnlyList<string> arguments, Action<string> onErrorLine)
				=> child.Start("/bin/cat", Array.Empty<string>(), onErrorLine);
			public void BeginErrorRead() => child.BeginErrorRead();
			public void Dispose() { if (Interlocked.Exchange(ref disposed, 1) == 0) child.Dispose(); }
		}

		private sealed class FaultAfterBytesStream : MemoryStream
		{
			private readonly int faultOffset;
			private bool faulted;
			private int readsAfterFault;
			public int ReadsAfterFault => Volatile.Read(ref readsAfterFault);
			public FaultAfterBytesStream(byte[] content, int faultOffset) : base(content)
				=> this.faultOffset = faultOffset;
			public override int Read(byte[] buffer, int offset, int count)
			{
				if (faulted)
				{
					Interlocked.Increment(ref readsAfterFault);
					return base.Read(buffer, offset, count);
				}
				if (Position >= faultOffset)
				{
					faulted = true;
					throw new IOException("synthetic partial-frame transport fault");
				}
				return base.Read(buffer, offset, Math.Min(count, faultOffset - (int)Position));
			}
		}

		private sealed class FragmentedStream : MemoryStream
		{
			public FragmentedStream(byte[] content) : base(content) { }
			public override int Read(byte[] buffer, int offset, int count) =>
				base.Read(buffer, offset, Math.Min(3, count));
		}

		private sealed class FixtureProcess : IFfmpegProcess
		{
			private volatile bool started;
			private int disposeCalls;
			public int DisposeCalls => Volatile.Read(ref disposeCalls);
			public ManualResetEventSlim Closed { get; } = new ManualResetEventSlim();
			public ManualResetEventSlim InputEnded { get; } = new ManualResetEventSlim();
			public MemoryStream Written { get; }
			private readonly Action beforeStart;
			public FixtureProcess(Stream output = null, Action beforeStart = null)
			{
				Written = new ObservedInput(InputEnded);
				Output = output ?? new MemoryStream(new byte[] { 1, 2, 3, 4 });
				this.beforeStart = beforeStart;
			}
			public bool Exited { get; set; }
			public IReadOnlyList<string> Arguments { get; private set; } = Array.Empty<string>();
			public bool HasExited => Exited || DisposeCalls != 0 || InputEnded.IsSet;
			public Stream Input => started ? Written : throw new InvalidOperationException("Not started");
			public Stream Output { get; }
			public void Start(string executable, IReadOnlyList<string> arguments, Action<string> onErrorLine)
			{
				beforeStart?.Invoke();
				Arguments = arguments;
				started = true;
				onErrorLine("Duration: 00:01:00.00");
			}
			public void BeginErrorRead() { }
			public void Dispose()
			{
				Interlocked.Increment(ref disposeCalls);
				Closed.Set();
			}
		}
	}
}
