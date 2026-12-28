// Licensed under the Open Software License v. 3.0.
using System;
using System.Buffers.Binary;
using System.Linq;
using TS3AudioBot.Audio;
using TSLib.Audio;

// The exact merge pipe, adapter and pinned native loader are linked.
// Only unused metadata and unrelated backend-mode flags are shimmed;
// this is not a full application build or service-mode admission test.
namespace TSLib.Audio { public sealed class Meta { public int Tag; } }
namespace TS3AudioBot.Audio {
    internal enum FfmpegProcessMode { Managed, NativeCanary }
    internal static class FfmpegProcessFactory { internal static FfmpegProcessMode ConfiguredMode => FfmpegProcessMode.Managed; }
    internal static class NativePcmGain { internal static bool IsNativeRequested => false; }
    internal static class NativeOpusEncoder { internal static bool IsNativeRequested => false; }
}
internal static class Program
{
    private sealed class Producer : IAudioPassiveProducer
    {
        private readonly byte[] data;
        private readonly Meta meta;
        private int cursor;
        public Producer(short[] samples,int tag)
        {
            data=new byte[samples.Length*2];
            for(int i=0;i<samples.Length;i++)BinaryPrimitives.WriteInt16LittleEndian(data.AsSpan(i*2,2),samples[i]);
            meta=new Meta{Tag=tag};
        }
        public int Read(byte[] buffer,int offset,int length,out Meta? value)
        {
            value=meta;
            int n=Math.Min(length,data.Length-cursor);
            Array.Copy(data,cursor,buffer,offset,n);
            cursor+=n;
            return n;
        }
        public void Dispose() { }
    }
    private static void Require(bool ok,string name){if(!ok)throw new InvalidOperationException(name);}
    private static void Compare(string name,int offset,int request,params short[][] tracks)
    {
        using var managed=new PassiveMergePipe();
        using var native=NativePcmMix.CreateNativePipe();
        for(int i=0;i<tracks.Length;i++){
            managed.Add(new Producer(tracks[i],i+1));
            native.Add(new Producer(tracks[i],i+1));
        }
        for(int i=0;i<4;i++){
            var a=Enumerable.Repeat((byte)0x5a,request+offset+8).ToArray();
            var b=(byte[])a.Clone();
            int x=managed.Read(a,offset,request,out var am);
            int y=native.Read(b,offset,request,out var bm);
            Require(x==y&&a.SequenceEqual(b)&&am?.Tag==bm?.Tag,name+" read "+i);
        }
        Console.WriteLine("PCM_MERGE_PARITY_PASS "+name);
    }
    public static void Main()
    {
        Require(BitConverter.IsLittleEndian,"little endian");
        using var configured=NativePcmMix.CreatePipe(); // unchanged default; does not load test image
        Compare("empty",0,16);
        Compare("single-bypass",0,24,new short[]{1,-2,32767,-32768});
        Compare("clip-after-sum",0,38,Enumerable.Repeat((short)30000,19).ToArray(),
            Enumerable.Repeat((short)30000,19).ToArray(),Enumerable.Repeat((short)-30000,19).ToArray());
        Compare("saturation-unequal-tail",0,38,new short[]{32767,-32768,5,-5,30000,-30000,1,2,3,4,5},
            new short[]{32767,-32768,-9,9,30000,-30000});
        Compare("multi-read-cap",0,8192,Enumerable.Repeat((short)11111,4000).ToArray(),
            Enumerable.Repeat((short)-22222,3000).ToArray());
        Compare("legacy-offset",4,20,new short[]{1,-2,3,-4},new short[]{-3,4,5,-6});
        Console.WriteLine("PCM_MERGE_MANAGED_NATIVE_PASS cases=6");
    }
}
