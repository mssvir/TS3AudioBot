// Licensed under the Open Software License v. 3.0.
using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot;
using TS3AudioBot.Audio;
using TS3AudioBot.Config;
using TS3AudioBot.Environment;
using TS3AudioBot.Helper;
using TS3AudioBot.Playlists;
using TS3AudioBot.ResourceFactories;
using TSLib.Audio;
using TSLib.Scheduler;

internal static class Program
{
    private static readonly TimeSpan Limit=TimeSpan.FromSeconds(5);
    private static void Require(bool ok,string message) { if(!ok)throw new InvalidOperationException(message); }
    private static void Finish(Task task)=>task.WaitAsync(Limit).GetAwaiter().GetResult();
    private static T Finish<T>(Task<T> task)=>task.WaitAsync(Limit).GetAwaiter().GetResult();
    private static TaskCompletionSource<T> Signal<T>()=>new TaskCompletionSource<T>(TaskCreationOptions.RunContinuationsAsynchronously);
    private static PlayResource Track(string name)=>new PlayResource("https://example.invalid/"+name+".m3u8",new AudioResource(name));
    private static MediaPlayResource Icy()=>new MediaPlayResource("https://example.invalid/icy",new AudioResource("icy"));
    private static readonly InvokerData Invoker=InvokerData.Anonymous;
    private static void Run(string name,Action action){action();Console.WriteLine("PLAYBACK_COMMAND_PASS "+name);}

    private sealed class Fake : IFfmpegProcess
    {
        internal readonly MemoryStream output;
        internal int DisposeCalls;
        internal bool Fail,Exited;
        internal Fake(bool empty=false){output=new MemoryStream(empty?Array.Empty<byte>():new byte[]{1,2,3,4});}
        public bool HasExited=>Exited||Volatile.Read(ref DisposeCalls)!=0;
        public Stream Input { get; }=new MemoryStream();
        public Stream Output=>output;
        public void Start(string executable,IReadOnlyList<string> arguments,Action<string> error) {
            if(Fail)throw new IOException("synthetic start failure");
            error("Duration: 00:01:00.00");
        }
        public void BeginErrorRead() { }
        public void Dispose()=>Interlocked.Increment(ref DisposeCalls);
    }
    private sealed class Rig : IDisposable
    {
        internal readonly DedicatedTaskScheduler Scheduler=new DedicatedTaskScheduler(default);
        internal readonly ResolveContext Resolver=new ResolveContext();
        internal readonly PlaylistManager Playlist=new PlaylistManager();
        internal readonly Player Player;
        internal readonly PlayManager Manager;
        internal int Starts,Stopped;
        internal Rig(params Fake[] processes)
        {
            var queue=new Queue<Fake>(processes);
            FfmpegProcessFactory.Create=()=>{Starts++;return queue.Dequeue();};
            var cfg=new ConfBot();
            Player=Finish(Scheduler.Invoke(()=>new Player(new ConfRoot(),cfg,Scheduler,default)));
            Manager=Finish(Scheduler.Invoke(()=>new PlayManager(cfg,Player,Playlist,Resolver,new Stats())));
            Finish(Scheduler.Invoke(()=>{
                Player.OnSongEnd+=Manager.SongStoppedEvent;
                Manager.PlaybackStopped+=(_,e)=>{Stopped++;return Task.CompletedTask;};
            }));
        }
        internal Task Command(Func<Task> action)=>Scheduler.InvokeAsync(action);
        internal void On(Action action)=>Finish(Scheduler.Invoke(action));
        internal void Check(string? name,int count)
        {
            On(()=>{
                Require(Manager.CurrentPlayData?.ResourceData.ResourceId==name,"wrong current resource");
                Require((Player.CurrentPlayerSource!=null)==(name!=null),"wrong source ownership");
                Require(Player.Paused==(name==null),"wrong pause state");
                Require(Starts==count,"wrong start count");
            });
        }
        internal void Play(string name)=>Finish(Command(()=>Manager.Play(Invoker,Track(name))));
        internal void ReadEof()
        {
            Require(Player.MergePipe.Read(new byte[8],0,8,out _)==0,"expected EOF");
            On(()=>{}); // FIFO barrier after actual producer event dispatch.
        }
        public void Dispose(){try{On(Player.Dispose);}finally{Scheduler.Dispose();}}
    }
    private static void LateResolve(bool stop,bool fail)
    {
        var next=new Fake();using var r=new Rig(next);
        var entered=Signal<bool>();var resolve=Signal<PlayResource>();
        r.Resolver.Resolve=_=>{entered.TrySetResult(true);return resolve.Task;};
        var old=r.Command(()=>r.Manager.Play(Invoker,"old"));
        Finish(entered.Task);
        if(stop)Finish(r.Command(r.Manager.Stop));else r.Play("new");
        if(fail)resolve.SetException(new AudioBotException("obsolete resolver failure"));else resolve.SetResult(Track("old"));
        Finish(old);
        r.Check(stop?null:"new",stop?0:1);
        r.On(()=>Require(stop||r.Playlist.Current?.AudioResource.ResourceId=="new","stale playlist replacement"));
    }
    private static void LateBeforeHook()
    {
        using var r=new Rig(new Fake());
        var entered=Signal<bool>();var release=Signal<bool>();
        r.On(()=>r.Manager.BeforeResourceStarted+=(_,e)=>{
            if(e.ResourceData.ResourceId!="old")return Task.CompletedTask;
            entered.TrySetResult(true);return release.Task;
        });
        var old=r.Command(()=>r.Manager.Play(Invoker,Track("old")));Finish(entered.Task);
        r.Play("new");release.SetResult(true);Finish(old);r.Check("new",1);
    }
    private static void LateIcy(bool stop,bool dispose)
    {
        using var r=new Rig(new Fake());var entered=Signal<bool>();var response=Signal<HttpResponseMessage>();
        WebWrapper.Respond=()=>{entered.TrySetResult(true);return response.Task;};
        var pending=r.Command(()=>r.Manager.Play(Invoker,Icy()));Finish(entered.Task);
        if(dispose)r.On(r.Player.Dispose);
        else if(stop)Finish(r.Command(r.Manager.Stop));
        else r.Play("new");
        var stream=new MemoryStream(new byte[]{1,2,3,4,0});
        var reply=new HttpResponseMessage(HttpStatusCode.OK){Content=new StreamContent(stream)};
        reply.Headers.TryAddWithoutValidation("icy-metaint","4");response.SetResult(reply);
        Finish(pending);Require(!stream.CanRead,"stale ICY response leak");
        if(dispose){
            r.On(()=>Require(r.Player.CurrentPlayerSource==null&&r.Player.Paused&&r.Starts==0,"disposed source revived"));
            try{Finish(r.Command(()=>r.Player.Play(Track("after-disposal"))));throw new InvalidOperationException("play after dispose accepted");}
            catch(ObjectDisposedException){}
        }else r.Check(stop?null:"new",stop?0:1);
    }
    private static void CurrentFailure()
    {
        var old=new Fake();var bad=new Fake{Fail=true};using var r=new Rig(old,bad);
        r.Play("old");
        bool error=false;
        try{r.Play("bad");}catch(AudioBotException){error=true;}
        Require(error&&old.DisposeCalls==1&&bad.DisposeCalls==1,"failed start not reported/retired");
        r.Check(null,2);
    }
    private static void LateStopHook()
    {
        using var r=new Rig(new Fake(),new Fake());r.Play("old");
        var entered=Signal<bool>();var release=Signal<bool>();
        r.On(()=>r.Manager.ResourceStopped+=(_,e)=>{entered.TrySetResult(true);return release.Task;});
        var stop=r.Command(r.Manager.Stop);Finish(entered.Task);
        r.Check(null,1);r.Play("new");release.SetResult(true);Finish(stop);r.Check("new",2);
        r.On(()=>Require(r.Stopped==0,"obsolete stopped notification"));
    }
    private static void DeferredEof(bool replace)
    {
        var old=new Fake(true){Exited=true};using var r=new Rig(old,new Fake());
        var entered=Signal<bool>();var release=Signal<bool>();var stopped=Signal<bool>();
        r.On(()=>{
            r.Manager.AfterResourceStarted+=(_,e)=>{
                if(e.ResourceData.ResourceId!="short")return Task.CompletedTask;
                entered.TrySetResult(true);return release.Task;
            };
            r.Manager.PlaybackStopped+=(_,e)=>{stopped.TrySetResult(true);return Task.CompletedTask;};
        });
        var play=r.Command(()=>r.Manager.Play(Invoker,Track("short")));Finish(entered.Task);
        r.ReadEof();
        if(replace)r.Play("new");
        release.SetResult(true);Finish(play);
        if(replace){r.Check("new",2);r.On(()=>Require(r.Stopped==0,"stale deferred EOF stopped replacement"));}
        else{Finish(stopped.Task);r.Check(null,1);r.On(()=>Require(r.Stopped==1,"EOF not exactly once"));}
    }
    private static void LateNextRetry()
    {
        using var r=new Rig(new Fake());
        var entered=Signal<bool>();var resolve=Signal<PlayResource>();int loads=0;
        r.Resolver.Resolve=_=>{loads++;entered.TrySetResult(true);return resolve.Task;};
        r.On(()=>{r.Playlist.Queue(new PlaylistItem(new AudioResource("old0")));r.Playlist.Queue(new PlaylistItem(new AudioResource("old1")));r.Playlist.Queue(new PlaylistItem(new AudioResource("old2")));r.Playlist.Index=0;});
        var next=r.Command(()=>r.Manager.Next(Invoker));Finish(entered.Task);
        r.Play("new");resolve.SetException(new AudioBotException("old next failed"));Finish(next);
        r.Check("new",1);r.On(()=>Require(loads==1&&r.Playlist.Index==0,"obsolete next retried or advanced"));
    }
    private sealed class MixSource : IAudioPassiveProducer
    {
        internal int Disposes;
        public int Read(byte[] buffer,int offset,int length,out Meta? meta){meta=null;return 0;}
        public void Dispose()=>Disposes++;
    }
    private static void RegisteredCleanup()
    {
        var proc=new Fake();using var r=new Rig(proc);r.Play("main");
        var mix=new MixSource();var removed=new MixSource();var neverRead=new MixSource();
        r.On(()=>{
            r.Player.MergePipe.Add(mix);
            r.Player.MergePipe.Add(removed);
            Require(r.Player.MergePipe.Count==3&&r.Player.MergePipe.Contains(removed),"registration count");
            var copy=new IAudioPassiveProducer[4];r.Player.MergePipe.CopyTo(copy,1);
            Require(ReferenceEquals(copy[3],removed),"copy registration");
            Require(r.Player.MergePipe.Remove(removed),"remove registration");
            r.Player.Stop();
            Require(r.Player.CurrentPlayerSource==null&&!r.Player.Paused&&r.Player.MergePipe.Count==1,"stop paused mixed source");
            r.Player.MergePipe.Add(neverRead);
            r.Player.Dispose();r.Player.Dispose();
            Require(mix.Disposes==1&&neverRead.Disposes==1&&removed.Disposes==0&&proc.DisposeCalls==1,"owned cleanup mismatch");
        });
        removed.Dispose();
    }
    public static void Main()
    {
        Run("late-resolver",()=>LateResolve(false,false));
        Run("stop-during-resolver",()=>LateResolve(true,false));
        Run("late-resolver-failure",()=>LateResolve(false,true));
        Run("late-before-hook",LateBeforeHook);
        Run("late-icy-play",()=>LateIcy(false,false));
        Run("stop-during-icy",()=>LateIcy(true,false));
        Run("dispose-during-icy",()=>LateIcy(false,true));
        Run("current-start-failure",CurrentFailure);
        Run("late-stop-hook",LateStopHook);
        Run("deferred-eof",()=>DeferredEof(false));
        Run("stale-deferred-eof",()=>DeferredEof(true));
        Run("late-next-retry",LateNextRetry);
        Run("registered-cleanup",RegisteredCleanup);
        Console.WriteLine("PLAYBACK_COMMAND_ALL_PASS cases=13");
    }
}
