// Licensed under the Open Software License v. 3.0.
using System;
using System.Buffers.Binary;
using System.Globalization;
using System.IO;
using System.Linq;
using TSLib;
using TSLib.Audio;

// Metadata-only shims for this isolated fixture. The three audio
// implementation/interface sources are linked without modification.
namespace TSLib {
    public readonly struct ClientId : IEquatable<ClientId> {
        public ushort Value { get; }
        public ClientId(ushort value) { Value=value; }
        public bool Equals(ClientId other)=>Value==other.Value;
        public override bool Equals(object? other)=>other is ClientId id&&Equals(id);
        public override int GetHashCode()=>Value.GetHashCode();
    }
}
namespace TSLib.Audio {
    public struct MetaIn { public ClientId Sender { get; set; } }
    public sealed class Meta { public MetaIn In; }
}
internal static class Program
{
    private static int Int(string s)=>int.Parse(s,NumberStyles.Integer,CultureInfo.InvariantCulture);
    private static void Require(bool ok,string message)
    { if(!ok)throw new InvalidOperationException(message); }
    private static void Main(string[] args)
    {
        Require(args.Length==1&&BitConverter.IsLittleEndian,"expected corpus on little-endian host");
        using var mix=new ClientMixdown();
        var rows=0;
        foreach(var line in File.ReadLines(args[0])){
            Require(++rows<=256,"row cap");
            var p=line.Split(' ',StringSplitOptions.RemoveEmptyEntries);
            Require(p.Length>0,"empty row");
            if(p[0]=="W"){
                Require(p.Length==5,"write fields");
                var sender=Int(p[1]);var frames=Int(p[2]);var left=Int(p[3]);var right=Int(p[4]);
                Require(sender>=1&&sender<=8&&frames>=1&&frames<=9000&&
                    left>=short.MinValue&&left<=short.MaxValue&&right>=short.MinValue&&right<=short.MaxValue,"invalid write");
                var data=new byte[frames*4];
                for(int i=0;i<data.Length;i+=4){
                    BinaryPrimitives.WriteInt16LittleEndian(data.AsSpan(i,2),(short)left);
                    BinaryPrimitives.WriteInt16LittleEndian(data.AsSpan(i+2,2),(short)right);
                }
                mix.Write(data,new Meta{In=new MetaIn{Sender=new ClientId((ushort)sender)}});
            }else if(p[0]=="R"){
                Require(p.Length==2,"read fields");
                var requested=Int(p[1]);
                Require(requested>=0&&requested<=32768&&requested%4==0,"invalid read");
                var output=new byte[requested+8];Array.Fill(output,(byte)0x5a);
                var count=mix.Read(output,0,requested,out _);
                Require(count>=0&&count<=requested&&count%4==0&&output.Skip(count).All(b=>b==0x5a),"invalid read/canary");
                Console.WriteLine(count.ToString(CultureInfo.InvariantCulture)+":"+Convert.ToHexString(output.AsSpan(0,count)).ToLowerInvariant());
            }else throw new InvalidOperationException("unknown operation");
        }
        Require(rows>0,"empty corpus");
    }
}
