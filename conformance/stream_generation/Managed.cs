// Licensed under the Open Software License v. 3.0.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot.Audio;
using TS3AudioBot.Config;
using TS3AudioBot.Helper;

internal static class Program
{
    private static readonly TimeSpan Limit=TimeSpan.FromSeconds(5);
    private const string Hls="https://example.invalid/fixture.m3u8";
    private static void Require(bool ok,string message) { if(!ok)throw new InvalidOperationException(message); }
    private static void Wait(ManualResetEventSlim value) { Require(value.Wait(Limit),"fixture barrier timed out"); }
    private static void Finish(Task task) { Require(task.Wait(Limit),"fixture task timed out"); task.GetAwaiter().GetResult(); }
    private static void Run(string name,Action action) { action();Console.WriteLine("STREAM_GENERATION_PASS "+name); }

    private sealed class DelayedRead : MemoryStream
    {
        internal readonly ManualResetEventSlim Entered=new ManualResetEventSlim();
        internal readonly ManualResetEventSlim Release=new ManualResetEventSlim();
        private readonly int returned;
        internal DelayedRead(int returned) { this.returned=returned; }
        public override int Read(byte[] buffer,int offset,int count) {
            Entered.Set();Wait(Release);
            for(int i=0;i<returned;i++)buffer[offset+i]=0x42;
            return returned;
        }
    }

    private sealed class Fake : IFfmpegProcess
    {
        internal readonly Stream output;
        internal readonly MemoryStream written=new MemoryStream();
        internal readonly ManualResetEventSlim Started=new ManualResetEventSlim();
        internal readonly ManualResetEventSlim Closed=new ManualResetEventSlim();
        internal ManualResetEventSlim? StartRelease;
        internal bool FailStart;
        internal bool Exited;
        internal int DisposeCalls;
        internal IReadOnlyList<string> Arguments=Array.Empty<string>();
        internal Fake(Stream? output=null) { this.output=output??new MemoryStream(new byte[]{1,2,3,4}); }
        public bool HasExited=>Exited||Volatile.Read(ref DisposeCalls)!=0;
        public Stream Input=>written;
        public Stream Output=>output;
        public void Start(string executable,IReadOnlyList<string> arguments,Action<string> error) {
            Arguments=arguments;Started.Set();
            if(StartRelease!=null)Wait(StartRelease);
            if(FailStart)throw new IOException("synthetic start failure");
            error("Duration: 00:01:00.00");
        }
        public void BeginErrorRead() { }
        public void Dispose() { Interlocked.Increment(ref DisposeCalls);Closed.Set(); }
    }
    private sealed class Factory
    {
        private readonly Queue<Fake> queue;
        internal int Starts;
        internal Factory(params Fake[] processes) { queue=new Queue<Fake>(processes); }
        internal IFfmpegProcess Create() { lock(queue) { Starts++;return queue.Dequeue(); } }
        internal FfmpegProducer Producer()=>new FfmpegProducer(new ConfToolsFfmpeg(),null!,default,Create);
    }
    private static void Start(FfmpegProducer p,string url=Hls)=>p.AudioStart(url).GetAwaiter().GetResult();
    private static int Read(FfmpegProducer p)=>p.Read(new byte[8],0,8,out _);

    private static void StaleRead(int count,bool seek)
    {
        var blocked=new DelayedRead(count);
        var old=new Fake(blocked){Exited=true};var next=new Fake();
        var factory=new Factory(old,next);
        using var producer=factory.Producer();
        int endings=0;producer.OnSongEnd+=(_,e)=>Interlocked.Increment(ref endings);
        Start(producer,seek?"synthetic":Hls);
        var read=Task.Run(()=>Read(producer));
        try {
            Wait(blocked.Entered);
            if(seek)producer.Seek(TimeSpan.FromSeconds(9)).GetAwaiter().GetResult();else Start(producer);
        } finally {blocked.Release.Set();}
        Finish(read);
        Require(read.Result==0&&old.DisposeCalls==1&&next.DisposeCalls==0&&endings==0&&factory.Starts==2,"stale read changed replacement");
        if(seek)Require(producer.Position==TimeSpan.FromSeconds(9)&&next.Arguments.Contains("00:00:09.000"),"seek offset");
        Require(Read(producer)==4,"replacement audio not available");
    }
    private static void DelayedEnd()
    {
        var old=new Fake(new MemoryStream()){Exited=true};var next=new Fake();
        var factory=new Factory(old,next);
        using var producer=factory.Producer();
        EventArgs? end=null;int endings=0;
        producer.OnSongEnd+=(_,e)=>{end=e;endings++;};
        Start(producer);
        Require(Read(producer)==0&&Read(producer)==0&&endings==1&&old.DisposeCalls==1,"EOF exactly once");
        Require(end!=null&&producer.IsCurrentEvent(end),"current EOF token");
        Start(producer);
        Require(!producer.IsCurrentEvent(end!)&&Read(producer)==4,"queued EOF survived replacement");
    }
    private static void RetryOnce()
    {
        var old=new Fake(new MemoryStream()){Exited=true};var retry=new Fake(new MemoryStream()){Exited=true};
        var factory=new Factory(old,retry);
        using var producer=factory.Producer();
        EventArgs? end=null;int endings=0;producer.OnSongEnd+=(_,e)=>{end=e;endings++;};
        Start(producer,"synthetic");
        Require(Read(producer)==0&&factory.Starts==2&&endings==0&&old.DisposeCalls==1,"recovery not started");
        Require(Read(producer)==0&&Read(producer)==0&&factory.Starts==2&&endings==1&&retry.DisposeCalls==1,"duplicate recovery/EOF");
        Require(end!=null&&producer.IsCurrentEvent(end),"retry EOF token");
        producer.AudioStop();Require(!producer.IsCurrentEvent(end!),"stop did not invalidate EOF");
    }
    private static void PendingStart(bool fail,bool stop)
    {
        var old=new Fake{StartRelease=new ManualResetEventSlim(),FailStart=fail};
        var next=new Fake();var factory=new Factory(old,next);
        using var producer=factory.Producer();
        var start=Task.Run(()=>producer.AudioStart("synthetic"));
        try {
            Wait(old.Started);
            if(stop)producer.AudioStop();else Start(producer);
        } finally {old.StartRelease.Set();}
        Finish(start);
        Require(old.DisposeCalls==1,"obsolete start not cleaned");
        if(stop)Require(Read(producer)==0&&factory.Starts==1,"obsolete start published after stop");
        else Require(next.DisposeCalls==0&&Read(producer)==4&&factory.Starts==2,"obsolete start retired replacement");
    }
    private static void DelayedIcy(bool stop)
    {
        var response=new TaskCompletionSource<HttpResponseMessage>(TaskCreationOptions.RunContinuationsAsynchronously);
        WebWrapper.Respond=()=>response.Task;
        var replacement=new Fake();var factory=new Factory(replacement);
        using var producer=factory.Producer();
        var pending=producer.AudioStartIcy("https://example.invalid/icy");
        var stream=new MemoryStream(new byte[]{1,2,3,4,0});
        var reply=new HttpResponseMessage(HttpStatusCode.OK){Content=new StreamContent(stream)};
        reply.Headers.TryAddWithoutValidation("icy-metaint","4");
        try {
            if(stop)producer.AudioStop();else Start(producer);
        } finally {response.SetResult(reply);}
        Finish(pending);
        Require(!stream.CanRead,"stale ICY response not disposed");
        if(stop)Require(Read(producer)==0&&factory.Starts==0,"stopped ICY spawned");
        else Require(Read(producer)==4&&factory.Starts==1&&replacement.DisposeCalls==0,"stale ICY replaced current source");
    }
    private static void Metadata()
    {
        // Keep the ICY reader in its first read; directly exercise the captured
        // callback as if a worker had copied it before source replacement.
        var input=new DelayedRead(0);
        var old=new Fake();var next=new Fake();var factory=new Factory(old,next);
        using var producer=factory.Producer();
        SongInfoChanged? observed=null;int count=0;
        producer.OnSongUpdated+=(_,e)=>{observed=e;count++;};
        var result=producer.StartIcyStream("synthetic",input,4);
        Require(result.Ok,"ICY source did not start");
        try {
            Wait(input.Entered);
            var callback=result.Value.OnMetaUpdated!;
            callback(new SongInfoChanged{Title="current"});
            Require(count==1&&observed!=null&&producer.IsCurrentEvent(observed),"current metadata");
            Start(producer);
            callback(new SongInfoChanged{Title="obsolete"});
            Require(count==1&&!producer.IsCurrentEvent(observed!)&&Read(producer)==4,"stale metadata accepted");
        } finally {input.Release.Set();}
    }
    public static void Main()
    {
        Run("late-pcm",()=>StaleRead(4,false));
        Run("late-eof",()=>StaleRead(0,false));
        Run("seek-fences-read",()=>StaleRead(4,true));
        Run("queued-eof",DelayedEnd);
        Run("bounded-recovery",RetryOnce);
        Run("late-successful-start",()=>PendingStart(false,false));
        Run("late-failed-start",()=>PendingStart(true,false));
        Run("stop-during-start",()=>PendingStart(false,true));
        Run("late-icy-response",()=>DelayedIcy(false));
        Run("stop-during-icy",()=>DelayedIcy(true));
        Run("queued-metadata",Metadata);
        Console.WriteLine("STREAM_GENERATION_ALL_PASS cases=11");
    }
}
