// Licensed under the Open Software License v. 3.0.
using NUnit.Framework;
using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot;
using TS3AudioBot.Audio;
using TS3AudioBot.Config;
using TS3AudioBot.Environment;
using TS3AudioBot.Playlists;
using TS3AudioBot.ResourceFactories;
using TSLib;
using TSLib.Audio;
using TSLib.Scheduler;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class PlayManagerLifecycleTests
	{
		private static TaskCompletionSource<bool> Signal() =>
			new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);

		private sealed class SilentEncoder : IOpusPacketStream
		{
			public int Bitrate { get; set; }
			public int Push(ReadOnlySpan<byte> input, Span<byte> output, out int consumed)
			{ consumed = input.Length; return 0; }
			public void Dispose() { }
		}

		private sealed class Process : IFfmpegProcess
		{
			private int disposed;
			public int Disposals => Volatile.Read(ref disposed);
			public volatile bool Exited;
			public bool Fail;
			public bool HasExited => Exited || Disposals != 0;
			public Stream Input => Stream.Null;
			public Stream Output => Stream.Null;
			public void Start(string executable, IReadOnlyList<string> args, Action<string> error)
			{
				if (Fail) throw new IOException("synthetic seek spawn failure");
			}
			public void BeginErrorRead() { }
			public void Dispose() => Interlocked.Increment(ref disposed);
		}

		private sealed class CountingArtifact : IDisposable
		{
			private int releases;
			public int Releases => Volatile.Read(ref releases);
			public void Dispose() => Interlocked.Increment(ref releases);
		}

		[Test]
		public void LegacyTemporaryPathCannotAuthorizeDeletion()
		{
			var path = Path.GetTempFileName();
			try
			{
				var resource = new PlayResource("fixture", new AudioResource("fixture", "fixture", "fixture"))
				{
					IsTemporaryFile = true,
					TemporaryFilePath = path
				};
				resource.CleanupTemporaryFile();
				Assert.IsTrue(File.Exists(path));
			}
			finally { File.Delete(path); }
		}

		[TestCase(false)]
		[TestCase(true)]
		public void OwnedArtifactIsRetiredOrTransferredExactlyOnce(bool transfer)
		{
			var artifact = new CountingArtifact();
			var resource = PlayResource.FromOwnedArtifact("fixture", new AudioResource("fixture", "fixture", "fixture"), artifact);
			resource.CleanupTemporaryFile();
			Assert.AreEqual(0, artifact.Releases);
			var recipient = transfer ? resource.TakeOwnedTemporaryArtifact() : null;
			resource.RetireUnpublishedArtifact();
			resource.RetireUnpublishedArtifact();
			Assert.IsNull(resource.TakeOwnedTemporaryArtifact());
			Assert.AreEqual(transfer ? 0 : 1, artifact.Releases);
			if (transfer)
			{
				Assert.AreSame(artifact, recipient);
				recipient.Dispose();
			}
			Assert.AreEqual(1, artifact.Releases);
		}

		private sealed class Resolver : IResourceResolver
		{
			public Func<AudioResource, Task<PlayResource>>? Resolve;
			public string ResolverFor => "fixture";
			public MatchCertainty MatchResource(ResolveContext ctx, string uri) => MatchCertainty.Never;
			public Task<PlayResource> GetResource(ResolveContext ctx, string uri) =>
				GetResourceById(ctx, new AudioResource(uri, uri, ResolverFor));
			public Task<PlayResource> GetResourceById(ResolveContext ctx, AudioResource resource) =>
				Resolve?.Invoke(resource) ?? Task.FromResult(new PlayResource(resource.ResourceId, resource));
			public string RestoreLink(ResolveContext ctx, AudioResource resource) => resource.ResourceId;
			public void Dispose() { }
		}

		private sealed class Fixture
		{
			public readonly DedicatedTaskScheduler Scheduler;
			public readonly Player Player;
			public readonly PlayManager Manager;
			public readonly PlaylistManager Playlist;
			public readonly List<Process> Processes = new List<Process>();
			public bool FailNext;
			public Fixture(DedicatedTaskScheduler scheduler, DbStore database, ResourceResolver resolver)
			{
				Scheduler = scheduler;
				var root = new ConfRoot();
				Player = new Player(root, root.Bot, scheduler, default,
					(codec, bitrate) => new EncoderPipe(codec, new SilentEncoder { Bitrate = bitrate }),
					() =>
					{
						var process = new Process { Fail = FailNext };
						FailNext = false;
						Processes.Add(process);
						return process;
					});
				Playlist = new PlaylistManager(new ConfPlaylists(), null);
				// Stats uses a scratch database; its timer is not enabled.
				var stats = new Stats(root, database, null, scheduler);
				Manager = new PlayManager(root.Bot, Player, Playlist, new ResolveContext(resolver, root.Bot), stats);
				Player.OnSongEnd += Manager.SongStoppedEvent;
				Player.OnSongUpdated += (_, e) => Manager.Update(e);
			}
			public Task Play(string id) => Manager.Play(InvokerData.Anonymous, Resource(id));
			public Task PlayQueue() => Manager.Play(InvokerData.Anonymous, new[]
			{
				new PlaylistItem(Resource("first").AudioResource),
				new PlaylistItem(Resource("second").AudioResource)
			});
			private static PlayResource Resource(string id) =>
				new PlayResource(id, new AudioResource(id, id, "fixture"));
			public void AssertPlaying(string id, int processes)
			{
				Assert.IsTrue(Manager.IsPlaying);
				Assert.AreEqual(id, Manager.CurrentPlayData.ResourceData.ResourceId);
				Assert.AreSame(Player.FfmpegProducer, Player.CurrentPlayerSource);
				Assert.AreEqual(processes, Processes.Count);
				Assert.AreEqual(0, Processes[processes - 1].Disposals);
				Assert.AreEqual(1, Player.MergePipe.Count);
			}
		}

		private static async Task WithFixture(Func<Fixture, CancellationToken, Task> test, Resolver? fixtureResolver = null)
		{
			using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
			using var scheduler = new DedicatedTaskScheduler(default);
			var directory = Path.Combine(Path.GetTempPath(), "playmanager-fixture-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(directory);
			try
			{
				var config = new ConfDb();
				config.Path.Value = Path.Combine(directory, "fixture.db");
				using var database = new DbStore(config);
				using var resolver = new ResourceResolver(new IResolver[] { fixtureResolver ?? new Resolver() });
				var fixture = await scheduler.Invoke(() => new Fixture(scheduler, database, resolver)).WaitAsync(timeout.Token);
				try { await test(fixture, timeout.Token); }
				finally
				{
					await scheduler.Invoke(() => fixture.Player.Dispose()).WaitAsync(TimeSpan.FromSeconds(3));
				}
			}
			finally { Directory.Delete(directory, true); }
		}

		[TestCase(false, false, false)]
		[TestCase(false, false, true)]
		[TestCase(false, true, false)]
		[TestCase(false, true, true)]
		[TestCase(true, false, false)]
		[TestCase(true, false, true)]
		[TestCase(true, true, false)]
		[TestCase(true, true, true)]
		public Task LateResolverCompletionCannotRestartSupersededPlay(bool byLink, bool replace, bool fails)
		{
			var entered = Signal();
			var completion = new TaskCompletionSource<PlayResource>(TaskCreationOptions.RunContinuationsAsynchronously);
			var resolver = new Resolver();
			AudioResource? requested = null;
			var artifact = new CountingArtifact();
			resolver.Resolve = resource =>
			{
				if (resource.ResourceId != "old") throw new InvalidOperationException("Unexpected fixture resolution");
				requested = resource;
				entered.TrySetResult(true);
				return completion.Task;
			};
			return WithFixture(async (f, token) =>
			{
				var starts = new List<string>();
				await f.Scheduler.Invoke(() =>
				{
					f.Manager.BeforeResourceStarted += (_, e) =>
					{
						starts.Add(e.ResourceData.ResourceId);
						return Task.CompletedTask;
					};
				}).WaitAsync(token);
				var pending = f.Scheduler.InvokeAsync(() => byLink
					? f.Manager.Play(InvokerData.Anonymous, "old", "fixture")
					: f.Manager.Play(InvokerData.Anonymous, new AudioResource("old", "old", "fixture")));
				try
				{
					await entered.Task.WaitAsync(token);
					if (replace) await f.Scheduler.InvokeAsync(() => f.Play("fresh")).WaitAsync(token);
					else await f.Scheduler.InvokeAsync(() => f.Manager.Stop()).WaitAsync(token);
				}
				finally
				{
					if (fails) completion.TrySetException(Error.LocalStr("synthetic delayed resolver failure"));
					else completion.TrySetResult(PlayResource.FromOwnedArtifact("old", requested ?? new AudioResource("old", "old", "fixture"), artifact));
					await pending.WaitAsync(token);
				}
				Assert.AreEqual(fails ? 0 : 1, artifact.Releases);
				await f.Scheduler.Invoke(() =>
				{
					if (replace)
					{
						f.AssertPlaying("fresh", 1);
						CollectionAssert.AreEqual(new[] { "fresh" }, starts);
						Assert.AreEqual(1, f.Playlist.CurrentList.Items.Count);
						Assert.AreEqual("fresh", f.Playlist.CurrentList.Items[0].AudioResource.ResourceId);
					}
					else
					{
						Assert.IsFalse(f.Manager.IsPlaying);
						Assert.IsNull(f.Player.CurrentPlayerSource);
						Assert.AreEqual(0, f.Processes.Count);
						Assert.AreEqual(0, f.Playlist.CurrentList.Items.Count);
						Assert.IsEmpty(starts);
					}
				}).WaitAsync(token);
			}, resolver);
		}

		[Test]
		public Task EnqueueWhilePlayingRetiresMetadataOnlyResolution()
		{
			var artifact = new CountingArtifact();
			var resolver = new Resolver
			{
				Resolve = resource => Task.FromResult(PlayResource.FromOwnedArtifact("queued", resource, artifact))
			};
			return WithFixture(async (f, token) =>
			{
				await f.Scheduler.InvokeAsync(() => f.Play("fresh")).WaitAsync(token);
				await f.Scheduler.InvokeAsync(() => f.Manager.Enqueue(InvokerData.Anonymous, "queued", "fixture")).WaitAsync(token);
				await f.Scheduler.Invoke(() =>
				{
					f.AssertPlaying("fresh", 1);
					Assert.AreEqual(1, artifact.Releases);
					Assert.AreEqual(2, f.Playlist.CurrentList.Items.Count);
					Assert.AreEqual("queued", f.Playlist.CurrentList.Items[1].AudioResource.ResourceId);
				}).WaitAsync(token);
			}, resolver);
		}

		[TestCase(false, false)]
		[TestCase(false, true)]
		[TestCase(true, false)]
		[TestCase(true, true)]
		public Task DelayedBeforeHookCannotRestartAfterStopOrNewPlay(bool replace, bool hookThrows) =>
			WithFixture(async (f, token) =>
			{
				var entered = Signal();
				var release = Signal();
				var artifact = new CountingArtifact();
				var old = PlayResource.FromOwnedArtifact("old", new AudioResource("old", "old", "fixture"), artifact);
				await f.Scheduler.Invoke(() =>
				{
					f.Manager.BeforeResourceStarted += async (_, e) =>
					{
						if (e.ResourceData.ResourceId != "old") return;
						entered.TrySetResult(true);
						await release.Task.WaitAsync(token);
						if (hookThrows) throw Error.LocalStr("superseded synthetic hook");
					};
				}).WaitAsync(token);
				var pending = f.Scheduler.InvokeAsync(() => f.Manager.Play(InvokerData.Anonymous, old));
				try
				{
					await entered.Task.WaitAsync(token);
					Assert.AreEqual(0, artifact.Releases);
					if (replace) await f.Scheduler.InvokeAsync(() => f.Play("fresh")).WaitAsync(token);
					else await f.Scheduler.InvokeAsync(() => f.Manager.Stop()).WaitAsync(token);
				}
				finally { release.TrySetResult(true); await pending.WaitAsync(token); }
				Assert.AreEqual(1, artifact.Releases);
				await f.Scheduler.Invoke(() =>
				{
					if (replace) f.AssertPlaying("fresh", 1);
					else
					{
						Assert.IsFalse(f.Manager.IsPlaying);
						Assert.IsNull(f.Player.CurrentPlayerSource);
						Assert.AreEqual(0, f.Processes.Count);
					}
				}).WaitAsync(token);
			});

		[TestCase(false)]
		[TestCase(true)]
		public Task PreStartFailureRetiresOwnedArtifactWithoutSpawning(bool hookThrows) =>
			WithFixture(async (f, token) =>
			{
				var artifact = new CountingArtifact();
				var play = PlayResource.FromOwnedArtifact(hookThrows ? "old" : "",
					new AudioResource("old", "old", "fixture"), artifact);
				await f.Scheduler.Invoke(() =>
				{
					if (hookThrows)
						f.Manager.BeforeResourceStarted += (_, __) => throw Error.LocalStr("synthetic hook failure");
				}).WaitAsync(token);
				Assert.ThrowsAsync<AudioBotException>(async () =>
					await f.Scheduler.InvokeAsync(() => f.Manager.Play(InvokerData.Anonymous, play)).WaitAsync(token));
				await f.Scheduler.Invoke(() =>
				{
					Assert.AreEqual(1, artifact.Releases);
					Assert.IsFalse(f.Manager.IsPlaying);
					Assert.IsNull(f.Player.CurrentPlayerSource);
					Assert.AreEqual(0, f.Processes.Count);
				}).WaitAsync(token);
			});

		[Test]
		public Task SynchronousHookFailureWaitsForAlreadyInvokedAsyncHook() =>
			WithFixture(async (f, token) =>
			{
				var artifact = new CountingArtifact();
				var play = PlayResource.FromOwnedArtifact("old", new AudioResource("old", "old", "fixture"), artifact);
				var release = Signal();
				var laterFailed = Signal();
				int laterCalls = 0;
				await f.Scheduler.Invoke(() =>
				{
					f.Manager.BeforeResourceStarted += async (_, __) =>
					{
						await release.Task.WaitAsync(token);
						Assert.AreEqual(0, artifact.Releases);
					};
					f.Manager.BeforeResourceStarted += (_, __) =>
					{
						laterFailed.TrySetResult(true);
						throw Error.LocalStr("synchronous fixture hook failure");
					};
					f.Manager.BeforeResourceStarted += (_, __) =>
					{
						laterCalls++;
						return Task.CompletedTask;
					};
				}).WaitAsync(token);
				var pending = f.Scheduler.InvokeAsync(() => f.Manager.Play(InvokerData.Anonymous, play));
				try
				{
					await laterFailed.Task.WaitAsync(token);
					await f.Scheduler.Invoke(() =>
					{
						Assert.AreEqual(0, artifact.Releases);
						Assert.AreEqual(0, laterCalls);
						Assert.IsFalse(pending.IsCompleted);
					}).WaitAsync(token);
				}
				finally
				{
					release.TrySetResult(true);
					Assert.ThrowsAsync<AudioBotException>(async () => await pending.WaitAsync(token));
				}
				await f.Scheduler.Invoke(() =>
				{
					Assert.AreEqual(1, artifact.Releases);
					Assert.AreEqual(0, laterCalls);
					Assert.AreEqual(0, f.Processes.Count);
				}).WaitAsync(token);
			});

		[TestCase(false)]
		[TestCase(true)]
		public Task DeferredNaturalEofAdvancesOnceOrIsInvalidatedByReplacement(bool replace) =>
			WithFixture(async (f, token) =>
			{
				var entered = Signal();
				var release = Signal();
				var ended = Signal();
				var advanced = Signal();
				int naturalStops = 0;
				await f.Scheduler.Invoke(() =>
				{
					f.Manager.AfterResourceStarted += async (_, e) =>
					{
						if (e.ResourceData.ResourceId == "first")
						{
							f.Player.Paused = true;
							entered.TrySetResult(true);
							await release.Task.WaitAsync(token);
						}
						if (e.ResourceData.ResourceId == "second") advanced.TrySetResult(true);
					};
					f.Manager.ResourceStopped += (_, e) =>
					{
						if (e.SongEndedByCallback) naturalStops++;
						return Task.CompletedTask;
					};
					f.Player.OnSongEnd += (_, e) => { ended.TrySetResult(true); return Task.CompletedTask; };
				}).WaitAsync(token);
				var pending = f.Scheduler.InvokeAsync(f.PlayQueue);
				try
				{
					await entered.Task.WaitAsync(token);
					await f.Scheduler.Invoke(() => f.Processes[0].Exited = true).WaitAsync(token);
					// Read EOF on a non-owner thread; the actual producer
					// generates the event and Player schedules delivery.
					await Task.Run(() => f.Player.FfmpegProducer.Read(new byte[4], 0, 4, out _)).WaitAsync(token);
					await ended.Task.WaitAsync(token);
					await f.Scheduler.Invoke(() =>
					{
						Assert.AreEqual(0, naturalStops);
						Assert.AreEqual(1, f.Processes.Count);
					}).WaitAsync(token);
					if (replace) await f.Scheduler.InvokeAsync(() => f.Play("fresh")).WaitAsync(token);
				}
				finally { release.TrySetResult(true); await pending.WaitAsync(token); }
				if (!replace) await advanced.Task.WaitAsync(token);
				await f.Scheduler.Invoke(() =>
				{
					f.AssertPlaying(replace ? "fresh" : "second", 2);
					Assert.AreEqual(replace ? 0 : 1, naturalStops);
					Assert.AreEqual(1, f.Processes[0].Disposals);
				}).WaitAsync(token);
			});

		[Test]
		public Task FailedSeekReportsErrorAndAdvancesPlaylistOnce() =>
			WithFixture(async (f, token) =>
			{
				int naturalStops = 0;
				await f.Scheduler.InvokeAsync(async () =>
				{
					f.Manager.ResourceStopped += (_, e) =>
					{
						if (e.SongEndedByCallback) naturalStops++;
						return Task.CompletedTask;
					};
					await f.PlayQueue();
					f.AssertPlaying("first", 1);
					f.Player.Paused = true;
					f.FailNext = true;
					Assert.Throws<AudioBotException>(() => f.Player.Seek(TimeSpan.FromSeconds(1)));
				}).WaitAsync(token);
				await f.Scheduler.Invoke(() =>
				{
					f.AssertPlaying("second", 3);
					Assert.AreEqual(1, naturalStops);
					Assert.AreEqual(1, f.Processes[0].Disposals);
					Assert.AreEqual(1, f.Processes[1].Disposals);
				}).WaitAsync(token);
			});
	}
}
