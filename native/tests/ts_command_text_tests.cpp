// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_command_text.h"
#include "mssv/ts_client_commands.h"
#include "mssv/ts_command_error.h"
#include "mssv/ts_notification.h"
#include "mssv/ts_command_requests.h"
#include "mssv/ts_client_lifecycle.h"
#include "mssv/ts_notification_dispatch.h"
#include "mssv/ts_command_response.h"
#include "mssv/ts_text_message.h"
#include "mssv/ts_client_event.h"
#include "mssv/ts_client_cache.h"
#include "mssv/ts_channel_event.h"
#include "mssv/ts_channel_cache.h"
#include "mssv/ts_channel_membership.h"
#include <limits>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void utf8()
{
    const std::array<std::string_view,8> good{
        "", "ASCII", "\xc2\x80", "\xdf\xbf", "\xe0\xa0\x80",
        "\xed\x9f\xbf", "\xf0\x90\x80\x80", "\xf4\x8f\xbf\xbf"};
    const std::array<std::string_view,12> bad{
        "\x80", "\xbf", "\xc0\x80", "\xc1\xbf", "\xc2",
        "\xe0\x9f\xbf", "\xed\xa0\x80", "\xe2\x82", "\xe2\x28\xa1",
        "\xf0\x8f\xbf\xbf", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80"};
    std::array<char,64> out{};
    for(const auto value:good){
        expect(valid_command_utf8(value),"valid UTF-8 boundary");
        expect(escape_command_value(value,out)==value.size(),"valid UTF-8 escape");
        expect(unescape_command_value(value,out)==value.size(),"valid UTF-8 unescape");
    }
    for(const auto value:bad){
        out.fill('x');const auto canary=out;
        expect(!valid_command_utf8(value),"invalid UTF-8 boundary");
        expect(!escape_command_value(value,out)&&out==canary,"invalid UTF-8 escape atomic");
        expect(!unescape_command_value(value,out)&&out==canary,"invalid UTF-8 unescape atomic");
        const std::array<CommandField,1> fields{{{"msg",value}}};
        expect(!build_command_text("cmd",fields,out)&&out==canary,"invalid UTF-8 command atomic");
    }
    std::array<char,command_text_limit+1> large{};
    expect(!valid_command_utf8(std::string_view(large.data(),large.size())),"UTF-8 length cap");
}
void parsing()
{
    ParsedCommandText parsed{};
    const auto named=CommandTextKind::named,response=CommandTextKind::response;
    expect(parse_command_text(R"(notifytextmessage invokerid=12 msg=a\sb\pc| invokerid=13 msg= -details)",named,parsed),
        "named multi-row with option");
    expect(parsed.name=="notifytextmessage"&&parsed.row_count==2&&parsed.field_count==4&&
        parsed.rows[0].first==0&&parsed.rows[0].count==2&&parsed.rows[1].first==2&&
        parsed.rows[1].count==2&&parsed.fields[3].value.empty()&&parsed.option_count==1&&
        parsed.options[0]=="details","borrowed rows and explicit empty");
    std::array<char,32> decoded{};
    const auto n=unescape_command_value(parsed.fields[1].value,decoded);
    expect(n&&std::string_view(decoded.data(),*n)=="a b|c","decode borrowed value");
    expect(parse_command_text(" clid=1 omega=abc== | clid=2 ",response,parsed)&&
        parsed.name.empty()&&parsed.row_count==2&&parsed.fields[1].value=="abc=="&&
        parsed.rows[1].count==1,"response first equals and no expansion");
    expect(parse_command_text("whoami",named,parsed)&&parsed.row_count==0&&
        parsed.name=="whoami","name only");
    expect(parse_command_text("clientlist -uid -away",named,parsed)&&
        parsed.row_count==0&&parsed.option_count==2,"option only");
    expect(parse_command_text("",response,parsed)&&parsed.row_count==0,"empty response");
    const std::array<CommandField,2> fields{{{"msg","a b|c"},{"omega","A/B=="}}};
    std::array<char,128> wire{};
    const auto length=build_command_text("cmd",fields,wire);
    expect(length&&parse_command_text(std::string_view(wire.data(),*length),named,parsed)&&
        parsed.field_count==2&&parsed.fields[1].value==R"(A\/B==)","serializer parser roundtrip");
    const std::array<std::string_view,13> bad{
        "", "cmd | a=b", "cmd a=b||c=d", "cmd a=b| ", "cmd a=b a=c",
        "cmd bare", "cmd =value", "cmd a=\x01", "cmd a=bad\\q",
        "cmd a=bad\\", "cmd -uid a=b", "cmd -uid -uid", "cmd -uid|a=b"};
    for(const auto input:bad){
        expect(parse_command_text("cmd a=b",named,parsed),"seed previous parse");
        expect(!parse_command_text(input,named,parsed)&&parsed.name.empty()&&
            parsed.field_count==0&&parsed.row_count==0&&parsed.option_count==0,"invalid clears output");
    }
    expect(!parse_command_text("a=b -uid",response,parsed),"response options rejected");
    expect(!parse_command_text("a=\xed\xa0\x80",response,parsed),"response invalid UTF-8");
    expect(!parse_command_text("a=b",static_cast<CommandTextKind>(99),parsed),"invalid kind");
    // All keys unique within each row; reuse across rows is allowed.
    std::string large;
    for(std::size_t i=0;i<command_row_limit;++i){
        if(i)large+='|';
        large+="a=b";
    }
    expect(parse_command_text(large,response,parsed)&&parsed.row_count==command_row_limit,"row limit");
    large+="|a=b";
    expect(!parse_command_text(large,response,parsed),"row overflow");
    large.clear();
    for(std::size_t i=0;i<command_field_limit;++i){
        if(i)large+=' ';
        large+="k"+std::to_string(i)+"=v";
    }
    expect(parse_command_text(large,response,parsed)&&parsed.field_count==command_field_limit,"field limit");
    expect(!parse_command_text(large+" extra=v",response,parsed),"row field overflow");
    const auto row=large;
    for(std::size_t i=1;i<command_total_field_limit/command_field_limit;++i)large+="|"+row;
    expect(parse_command_text(large,response,parsed)&&parsed.field_count==command_total_field_limit,"total field limit");
    expect(!parse_command_text(large+"|a=b",response,parsed),"total field overflow");
}
void multi_serialization()
{
    const std::array<CommandField,1> shared{{{"cid","42"}}};
    const std::array<std::string_view,2> ids{"1","2"},values{"a b|c",""};
    const std::array<CommandColumn,2> columns{{{"clid",ids},{"msg",values}}};
    const std::array<std::string_view,2> options{"uid","away"};
    std::array<char,256> out{};
    out.fill('x');
    const auto size=build_multi_command_text("cmd",shared,columns,options,out);
    const std::string_view expected=R"(cmd cid=42 clid=1 msg=a\sb\pc| clid=2 msg= -uid -away)";
    expect(size==expected.size()&&std::string_view(out.data(),*size)==expected&&out[*size]=='x',
        "managed shared/column/option wire order");
    ParsedCommandText parsed{};
    expect(parse_command_text(std::string_view(out.data(),*size),CommandTextKind::named,parsed)&&
        parsed.row_count==2&&parsed.rows[0].count==3&&parsed.rows[1].count==2&&
        parsed.option_count==2&&parsed.fields[4].value.empty(),"multi serializer parser roundtrip");
    const auto plain=build_command_text("cmd",shared,out);
    std::array<char,256> second{};
    expect(plain&&build_multi_command_text("cmd",shared,{},{},second)==plain&&
        std::equal(out.begin(),out.begin()+*plain,second.begin()),"single row parity");
    const auto only=build_multi_command_text("clientlist",{},{},options,out);
    expect(only&&std::string_view(out.data(),*only)=="clientlist -uid -away","options only");
    out.fill('x');const auto canary=out;
    expect(!build_multi_command_text("cmd",shared,columns,options,std::span{out}.first(*size-1))&&
        out==canary,"short output atomic");
    const std::array<CommandColumn,2> mismatch{{{"clid",ids},{"msg",std::span{values}.first(1)}}};
    const std::array<CommandColumn,1> empty{{{"clid",{}}}},collision{{{"cid",ids}}};
    const std::array<CommandColumn,2> duplicate{{{"clid",ids},{"clid",values}}};
    const std::array<std::string_view,2> duplicate_options{"uid","uid"},bad_options{"uid","-away"};
    expect(!build_multi_command_text("cmd",shared,mismatch,options,out)&&out==canary,"unequal columns");
    expect(!build_multi_command_text("cmd",shared,empty,options,out)&&out==canary,"empty column");
    expect(!build_multi_command_text("cmd",shared,collision,options,out)&&out==canary,"shared key collision");
    expect(!build_multi_command_text("cmd",shared,duplicate,options,out)&&out==canary,"duplicate columns");
    expect(!build_multi_command_text("cmd",shared,columns,duplicate_options,out)&&out==canary,"duplicate option");
    expect(!build_multi_command_text("cmd",shared,columns,bad_options,out)&&out==canary,"invalid option");
    const std::array<std::string_view,1> invalid{"\xed\xa0\x80"};
    const std::array<CommandColumn,1> invalid_column{{{"msg",invalid}}};
    expect(!build_multi_command_text("cmd",{},invalid_column,{},out)&&out==canary,"invalid UTF-8 atomic");
    std::array<std::string_view,command_row_limit+1> many{};
    const std::array<CommandColumn,1> too_many_rows{{{"id",many}}};
    expect(!build_multi_command_text("cmd",{},too_many_rows,{},out)&&out==canary,"row cap");
    const std::string big(command_text_limit,'a');
    const std::array<std::string_view,1> big_values{big};
    const std::array<CommandColumn,1> big_column{{{"msg",big_values}}};
    expect(!build_multi_command_text("cmd",{},big_column,{},out)&&out==canary,"text cap");
}
void client_commands()
{
    ClientInitFields init{};
    init.nickname="Radio Bot";init.version="3.5.6";init.platform="Linux";
    init.output_hardware=false;init.default_channel="/Music";
    init.server_password_hash="AA+/=";init.version_sign="AB/C=";
    init.key_offset=std::numeric_limits<std::uint64_t>::max();init.hwid="uid==";
    std::array<char,1024> out{};
    out.fill('x');
    const auto n=build_clientinit_command(init,out);
    const std::string_view expected=
        R"(clientinit client_nickname=Radio\sBot client_version=3.5.6 client_platform=Linux)"
        R"( client_input_hardware=1 client_output_hardware=0 client_default_channel=\/Music)"
        R"( client_default_channel_password= client_server_password=AA+\/= client_meta_data=)"
        R"( client_version_sign=AB\/C= client_key_offset=18446744073709551615)"
        R"( client_nickname_phonetic= client_default_token= hwid=uid==)";
    expect(n==expected.size()&&std::string_view(out.data(),*n)==expected&&out[*n]=='x',
        "clientinit managed field order and unsigned offset");
    ParsedCommandText parsed{};
    expect(parse_command_text(std::string_view(out.data(),*n),CommandTextKind::named,parsed)&&
        parsed.name=="clientinit"&&parsed.row_count==1&&parsed.field_count==14&&
        parsed.fields[6].value.empty(),"clientinit lexical roundtrip");
    out.fill('x');const auto canary=out;
    expect(!build_clientinit_command(init,std::span{out}.first(*n-1))&&out==canary,"short init atomic");
    init.nickname=std::string_view("a\0b",3);
    expect(!build_clientinit_command(init,out)&&out==canary,"invalid nickname atomic");
    init.nickname="bot";init.key_offset=0;
    const auto zero=build_clientinit_command(init,out);
    expect(zero&&std::string_view(out.data(),*zero).find(" client_key_offset=0 ")!=std::string_view::npos,
        "zero key offset");
    const auto quit=build_clientdisconnect_command(DisconnectReason::left_server,"Bye | all",out);
    expect(quit&&std::string_view(out.data(),*quit)==R"(clientdisconnect reasonid=8 reasonmsg=Bye\s\p\sall)",
        "managed voluntary disconnect");
    const auto empty=build_clientdisconnect_command(DisconnectReason::socket_error,"",out);
    expect(empty&&std::string_view(out.data(),*empty)=="clientdisconnect reasonid=1000 reasonmsg=",
        "known reason and empty message");
    out.fill('x');
    expect(!build_clientdisconnect_command(static_cast<DisconnectReason>(12),"bye",out)&&out==canary,
        "unknown reason atomic");
    expect(!build_clientdisconnect_command(DisconnectReason::left_server,"bye",std::span{out}.first(1))&&
        out==canary,"short disconnect atomic");
}
void command_errors()
{
    const auto success=parse_command_error("error id=0 msg=ok return_code=42");
    expect(success&&success->ok()&&success->message=="ok"&&success->return_code=="42"&&
        !success->extra_message&&!success->failed_permission_id,"successful command correlation");
    const auto failure=parse_command_error(R"(error msg=insufficient\spermission id=2568 failed_permid=65535 extra_msg=a\pb return_code=007 future=x)");
    expect(failure&&!failure->ok()&&failure->id==2568&&failure->failed_permission_id==65535&&
        failure->return_code=="007"&&failure->extra_message==R"(a\pb)","error optional fields");
    std::array<char,64> decoded{};
    const auto n=unescape_command_value(failure->message,decoded);
    expect(n&&std::string_view(decoded.data(),*n)=="insufficient permission","escaped error text");
    const auto max=parse_command_error("error id=4294967295 msg= return_code= extra_msg=");
    expect(max&&max->id==std::numeric_limits<std::uint32_t>::max()&&max->message.empty()&&
        max->return_code.has_value()&&max->return_code->empty()&&
        max->extra_message.has_value()&&max->extra_message->empty(),"unknown code and explicit empty fields");
    const auto unsolicited=parse_command_error("error id=1 msg=failed failed_permid=0");
    expect(unsolicited&&!unsolicited->return_code&&unsolicited->failed_permission_id==0,
        "absent correlation and zero permission");
    const std::array<std::string_view,17> bad{
        "", "notify id=0 msg=ok", "error", "error msg=ok", "error id=0",
        "error id= msg=ok", "error id=-1 msg=ok", "error id=+1 msg=ok",
        "error id=4294967296 msg=ok", "error id=0x1 msg=ok", "error id=1abc msg=ok",
        "error id=0 msg=ok id=1", "error id=0 msg=bad\\q",
        "error id=0 msg=ok failed_permid=65536", "error id=0 msg=ok failed_permid=1x",
        "error id=0 msg=ok|id=1 msg=fail", "error id=0 msg=ok -uid"};
    for(const auto input:bad)expect(!parse_command_error(input),"malformed error rejected");
}
void shared_rows()
{
    ParsedCommandText parsed{};
    const auto kind=CommandTextKind::response;
    std::array<CommandField,command_field_limit> row{};
    expect(parse_command_text(R"(cid=42 name=a\sb clid=1 only_first=x|clid=2|clid=3)",kind,parsed),
        "shared prefix fixture");
    expect(shared_command_prefix(parsed)==2,"stop sharing at first repeated key");
    const auto n=expand_shared_command_row(parsed,2,row);
    expect(n==3&&row[0].key=="cid"&&row[0].value=="42"&&row[1].value==R"(a\sb)"&&
        row[2].key=="clid"&&row[2].value=="3","borrowed shared row");
    expect(expand_shared_command_row(parsed,0,row)==4&&row[3].key=="only_first",
        "row zero unchanged");
    expect(parse_command_text("a=1 b=2 c=3|x=4|b=5",kind,parsed)&&
        shared_command_prefix(parsed)==1,"later row collision globally stops prefix");
    expect(parse_command_text("a=1|b=2",kind,parsed)&&shared_command_prefix(parsed)==1&&
        expand_shared_command_row(parsed,1,row)==2,"all first fields shared");
    expect(parse_command_text("a=1 b=2|a=3",kind,parsed)&&shared_command_prefix(parsed)==0&&
        expand_shared_command_row(parsed,1,row)==1&&row[0].value=="3","no shared prefix");
    expect(parse_command_text("a=1",kind,parsed)&&shared_command_prefix(parsed)==0&&
        expand_shared_command_row(parsed,0,row)==1,"single row unchanged");
    row.fill({"canary","unchanged"});
    const auto unchanged=[&]{
        return std::all_of(row.begin(),row.end(),[](const CommandField& f){
            return f.key=="canary"&&f.value=="unchanged";
        });
    };
    expect(!expand_shared_command_row(parsed,1,row)&&unchanged(),"bad row index atomic");
    expect(!expand_shared_command_row(parsed,0,std::span<CommandField>{})&&unchanged(),
        "short output atomic");
    parsed.rows[0].count=std::numeric_limits<std::size_t>::max();
    expect(!expand_shared_command_row(parsed,0,row)&&unchanged(),"invalid row metadata");
    expect(parse_command_text("",kind,parsed)&&shared_command_prefix(parsed)==0&&
        !expand_shared_command_row(parsed,0,row)&&unchanged(),"empty response");
    std::string wire="shared=1|";
    for(std::size_t i=0;i<command_field_limit;++i){
        if(i)wire+=' ';
        wire+="k"+std::to_string(i)+"=v";
    }
    expect(parse_command_text(wire,kind,parsed)&&shared_command_prefix(parsed)==1&&
        !expand_shared_command_row(parsed,1,row)&&unchanged(),"expanded field cap atomic");
}
void notification_classification()
{
    using K=IncomingCommandKind;using N=NotificationKind;
    ParsedCommandText parsed{};
    for(const auto& entry:notification_names){
        expect(notification_kind(entry.wire)==entry.kind,"managed table lookup");
        const auto result=classify_incoming_command(entry.wire,parsed);
        expect(result.notification==entry.kind&&parsed.name==entry.wire&&
            result.kind==(entry.kind==N::CommandError?K::command_error:K::notification),
            "all known names classified");
    }
    auto result=classify_incoming_command("notifytextmessage invokerid=12 msg=hi",parsed);
    expect(result.kind==K::notification&&result.notification==N::TextMessage&&
        parsed.field_count==2,"notification payload");
    result=classify_incoming_command("initivexpand2 beta=abc",parsed);
    expect(result.kind==K::notification&&result.notification==N::InitIvExpand2,"handshake type");
    result=classify_incoming_command("error id=0 msg=ok return_code=7",parsed);
    expect(result.kind==K::command_error&&result.notification==N::CommandError,"error routing class");
    result=classify_incoming_command("channellist cid=1 channel_topic|cid=2 channel_topic",parsed);
    expect(result.kind==K::notification&&result.notification==N::ChannelList&&
        parsed.row_count==2&&parsed.fields[1].key=="channel_topic"&&parsed.fields[1].value.empty(),
        "TeaSpeak channel list accepts empty field tokens");
    result=classify_incoming_command("cid=401 client_away_message",parsed);
    expect(result.kind==K::response&&parsed.field_count==2&&parsed.fields[1].value.empty(),
        "TeaSpeak response accepts an empty optional field");
    expect(classify_incoming_command("notifyfuture field",parsed).kind==K::invalid&&
        classify_incoming_command("channellist cid=1 cid",parsed).kind==K::invalid,
        "empty-field mode preserves command names and duplicate checks");
    result=classify_incoming_command("clid=1|clid=2",parsed);
    expect(result.kind==K::response&&parsed.row_count==2&&parsed.name.empty(),"response without spaces");
    result=classify_incoming_command(" ",parsed);
    expect(result.kind==K::response&&parsed.row_count==0,"empty response");
    result=classify_incoming_command("notifyfuture field=value",parsed);
    expect(result.kind==K::unknown_notification&&result.notification==N::Unknown&&
        parsed.name=="notifyfuture","unknown is not response");
    using H=UnknownCommandHead;
    static_assert(static_cast<unsigned>(H::notify_client_info)==6);
    // Synthetic fields only; live evidence identified the name and bare
    // field error, not the actual payload or a typed response schema.
    std::string observed="notifyclientinfo clid=7 client_away_message client_description=";
    observed.append(1818-observed.size(),'x');
    CommandLexicalDiagnostic client_info_diagnostic{};
    result=classify_incoming_command(observed,parsed,&client_info_diagnostic);
    expect(result.kind==K::unknown_notification&&result.notification==N::Unknown&&
        parsed.name=="notifyclientinfo"&&parsed.field_count==3&&
        parsed.fields[1].key=="client_away_message"&&parsed.fields[1].value.empty()&&
        client_info_diagnostic.issue==CommandTextIssue::none,
        "observed TeaSpeak name accepts bare fields without typed routing");
    expect(classify_incoming_command("notifyclientinfo clid=7 clid",parsed).kind==K::invalid&&
        classify_incoming_command("notifyclientinfo -uid",parsed).kind==K::invalid&&
        classify_incoming_command("notifyclientinfo a=bad\\q",parsed).kind==K::invalid&&
        classify_incoming_command("notifyclientinfox client_away_message",parsed).kind==K::invalid&&
        classify_incoming_command("error id=0 msg",parsed).kind==K::invalid,
        "exact lexical exception keeps structural and strict error checks");
    const std::array diagnostic_cases{
        std::pair{std::string_view{"notifyclientlist clid=7 client_away_message"},H::notify_client_list},
        std::pair{std::string_view{"notifychannellist cid=7 channel_topic"},H::notify_channel_list},
        std::pair{std::string_view{"notifyfuture secret_value"},H::other_notify},
        std::pair{std::string_view{"private_token field"},H::other_name},
        std::pair{std::string_view{"client_nickname clid=7 client_away_message"},H::client_field},
        std::pair{std::string_view{"cid channel_topic"},H::cid}
    };
    for(const auto& entry:diagnostic_cases){
        CommandLexicalDiagnostic diagnostic{};
        expect(classify_incoming_command(entry.first,parsed,&diagnostic).kind==K::invalid&&
            diagnostic.issue==CommandTextIssue::bare_field&&diagnostic.notification==N::Unknown&&
            diagnostic.unknown_head==entry.second&&parsed.field_count==0,
            "unknown bare-field diagnostics never change routing");
    }
    CommandLexicalDiagnostic known_diagnostic{};
    expect(classify_incoming_command("channellist cid=7 channel_topic",parsed,&known_diagnostic).kind==K::notification&&
        known_diagnostic.unknown_head==H::none,"known message unchanged");
    expect(classify_incoming_command("notifyfuture field=value",parsed,&known_diagnostic).kind==K::unknown_notification&&
        known_diagnostic.unknown_head==H::none,"valid unknown message unchanged");
    const std::array<std::string_view,7> bad{
        "Notifytextmessage msg=hi","notifytextmessage -uid","error id=0 msg=bad\\q",
        "clid=1||clid=2","|a=b","notifyclientmoved clid=1 clid=2","a=\xed\xa0\x80"};
    using I=CommandTextIssue;
    constexpr std::array reasons{I::invalid_name,I::incoming_option,I::invalid_value,
        I::empty_row,I::invalid_name,I::duplicate_field,I::invalid_input};
    constexpr std::array names{N::Unknown,N::TextMessage,N::CommandError,
        N::Unknown,N::Unknown,N::ClientMoved,N::Unknown};
    for(std::size_t i=0;i<bad.size();++i){
        CommandLexicalDiagnostic diagnostic{};
        const auto invalid=classify_incoming_command(bad[i],parsed,&diagnostic);
        expect(invalid.kind==K::invalid&&parsed.name.empty()&&parsed.row_count==0&&
            parsed.field_count==0&&parsed.option_count==0,"invalid incoming clears output");
        expect(diagnostic.issue==reasons[i]&&diagnostic.notification==names[i]&&
            diagnostic.size==bad[i].size(),"invalid incoming returns only typed diagnostics");
    }
}
void request_tracking()
{
    CommandRequests<2> requests;
    using K=RequestCompletionKind;
    const auto a=requests.reserve(100,10,50),b=requests.reserve(200,10,100);
    expect(a&&b&&a->code==1&&b->code==2&&requests.size()==2,"bounded requests");
    expect(!requests.reserve(300,10,50)&&!requests.reset_new_session(),"full and active reset");
    std::array<char,128> out{};
    const auto n=build_tracked_command("whoami",{},b->code,out);
    expect(n&&std::string_view(out.data(),*n)=="whoami return_code=2","tracked wire");
    const auto err=parse_command_error("error id=0 msg=ok return_code=2");
    expect(err.has_value(),"error parse");
    const auto result=requests.complete(*err,20);
    expect(result.kind==K::completed&&result.request&&result.request->token==200,"out of order code");
    expect(requests.complete(*err,21).kind==K::unmatched,"duplicate completion");
    expect(!requests.reserve(100,21,50),"duplicate token");
    const auto noncanonical=parse_command_error("error id=0 msg=ok return_code=01");
    expect(noncanonical&&requests.complete(*noncanonical,30).kind==K::invalid_code&&requests.size()==1,
        "noncanonical echo rejected");
    const auto no_code=parse_command_error("error id=1 msg=failed");
    expect(no_code&&requests.complete(*no_code,30).kind==K::unsolicited,"unsolicited error");
    expect(!requests.expire_one(59)&&requests.expire_one(60)->token==100,"deadline");
    const auto c=requests.reserve(300,61,1);
    expect(c&&c->code==3&&requests.cancel(3)->token==300,"cancel and no reuse");
    const auto e=requests.reserve(400,62,1);
    const auto late=parse_command_error("error id=0 msg=ok return_code=4");
    expect(e&&late&&requests.complete(*late,63).kind==K::expired,"late completion");
    expect(!requests.reserve(500,0,0)&&
        !requests.reserve(500,std::numeric_limits<std::uint64_t>::max(),1),"invalid deadlines");
    expect(requests.reserve(500,64,5).has_value()&&requests.drain_one()->token==500&&
        requests.reset_new_session()&&requests.reserve(600,0,1)->code==1,"new session drain");
    out.fill('x');const auto canary=out;
    const std::array<CommandField,1> duplicate{{{"return_code","9"}}};
    expect(!build_tracked_command("whoami",duplicate,1,out)&&out==canary,"duplicate code atomic");
}
void client_lifecycle()
{
    using P=ClientPhase;using M=ClientHandshakeMode;
    const auto init=parse_initserver(R"(initserver aclid=65535 pv=123 virtualserver_version=3.13.7 virtualserver_platform=Linux future=x)");
    expect(init&&init->client_id==65535&&init->protocol_version==123&&
        init->server_platform=="Linux","initserver identity fields");
    const std::string_view teaspeak="initserver virtualserver_welcomemessage aclid=7 virtualserver_platform=Linux";
    ParsedCommandText bare{};
    const auto from_teaspeak=parse_initserver(teaspeak);
    expect(classify_incoming_command(teaspeak,bare).notification==NotificationKind::InitServer&&
        bare.field_count==3&&bare.fields[0].key=="virtualserver_welcomemessage"&&
        bare.fields[0].value.empty()&&from_teaspeak&&from_teaspeak->client_id==7,
        "TeaSpeak bare initserver fields are empty values");
    expect(!parse_initserver("initserver aclid virtualserver_welcomemessage")&&
        !parse_initserver("initserver aclid=7 aclid")&&
        !parse_initserver("initserver aclid=7 virtualserver_welcomemessage virtualserver_welcomemessage=hi")&&
        !parse_command_text("clientinit client_nickname",CommandTextKind::named,bare)&&
        !parse_command_text("notifyclientupdated clid=7 client_nickname",CommandTextKind::named,bare),
        "required values and duplicate fields remain strict");
    std::string long_init="initserver aclid=7";
    for(unsigned i=0;i<70;++i)long_init+=" x"+std::to_string(i)+"=v";
    expect(parse_initserver(long_init)&&parse_initserver(long_init)->client_id==7,
        "documented wide initserver schema");
    ParsedCommandText wide{};
    expect(classify_incoming_command(long_init,wide).notification==NotificationKind::InitServer&&
        wide.field_count==71,"wide initserver classification");
    expect(!parse_initserver(long_init+" aclid=8"),"wide duplicate client id rejected");
    for(unsigned i=70;i<128;++i)long_init+=" x"+std::to_string(i)+"=v";
    expect(!parse_initserver(long_init),"wide initserver still bounded");
    for(const std::string_view bad:{"initserver","initserver aclid=0","initserver aclid=65536",
        "initserver aclid=1x","initserver aclid=1|aclid=2","initserver aclid=1 pv=-1"})
        expect(!parse_initserver(bad),"invalid initserver");
    ClientLifecycle state;
    const auto first=state.begin(M::modern);
    expect(first&&state.phase()==P::handshake&&!state.application_ready(),"modern start");
    expect(!state.begin(M::legacy)&&!state.authenticated_initserver(*first,*init),"no premature activation");
    expect(state.trusted_keys_prepared(*first)&&!state.clientinit_committed(*first),"clientek required");
    expect(state.clientek_committed(*first)&&!state.clientek_committed(*first)&&
        state.clientinit_committed(*first)&&!state.application_ready(),"pending clientinit");
    expect(!state.authenticated_initserver(*first+1,*init)&&
        state.authenticated_initserver(*first,*init)&&state.application_ready()&&
        state.client_id()==65535,"confirmed initserver transition");
    expect(state.disconnect_committed(*first)&&!state.application_ready()&&state.close(*first)&&
        state.client_id()==0,"disconnect and clear");
    const auto second=state.begin(M::legacy);
    expect(second&&*second!=*first&&!state.close(*first)&&state.trusted_keys_prepared(*second)&&
        !state.clientek_committed(*second)&&state.clientinit_committed(*second),"legacy and stale callback");
    expect(state.close(*second)&&state.phase()==P::disconnected,"close pending attempt");
}
void notification_dispatch()
{
    using N=NotificationKind;using D=DispatchResult;
    NotificationDispatcher dispatcher;
    unsigned calls=0;
    const auto handler=[](void* context,N kind,const ParsedCommandText& parsed) noexcept{
        if(kind!=N::TextMessage||parsed.row_count!=1||parsed.field_count!=1||
            parsed.fields[0].key!="msg")return false;
        ++*static_cast<unsigned*>(context);return true;
    };
    expect(!dispatcher.bind(N::Unknown,handler,&calls)&&
        !dispatcher.bind(N::CommandError,handler,&calls)&&
        !dispatcher.bind(N::TextMessage,nullptr,&calls),"invalid bindings");
    expect(dispatcher.dispatch("notifytextmessage msg=hi")==D::unhandled&&
        dispatcher.bind(N::TextMessage,handler,&calls)&&
        !dispatcher.bind(N::TextMessage,handler,&calls),"single handler");
    expect(dispatcher.dispatch("notifytextmessage msg=hi")==D::handled&&calls==1,"dispatch");
    expect(dispatcher.dispatch("notifytextmessage clid=1")==D::rejected&&calls==1,"schema rejection");
    expect(dispatcher.dispatch("notifyfuture msg=hi")==D::unknown&&
        dispatcher.dispatch("error id=0 msg=ok")==D::not_notification&&
        dispatcher.dispatch("a=b")==D::not_notification&&
        dispatcher.dispatch("notifytextmessage msg=bad\\q")==D::invalid&&calls==1,"separate lanes");
    expect(dispatcher.unbind(N::TextMessage)&&!dispatcher.unbind(N::TextMessage)&&
        dispatcher.dispatch("notifytextmessage msg=hi")==D::unhandled,"unbind");
    expect(dispatcher.bind(N::TextMessage,handler,&calls),"rebind");
    dispatcher.clear();
    expect(dispatcher.dispatch("notifytextmessage msg=hi")==D::unhandled,"clear");
}

void typed_text_messages()
{
    using T=TextMessageTarget;
    const auto direct=parse_text_message(R"(notifytextmessage targetmode=1 msg=hi\sthere target=42 invokerid=17 invokername=A\sB invokeruid=abc= return_code=)");
    expect(direct&&direct->target_mode==T::private_client&&direct->invoker_id==17&&
        direct->target_client_id==42&&direct->invoker_name==R"(A\sB)"&&
        direct->message==R"(hi\sthere)"&&direct->invoker_uid=="abc="&&
        direct->return_code&&direct->return_code->empty(),"typed private message");
    const auto channel=parse_text_message("notifytextmessage invokerid=65535 invokername=x msg= targetmode=2");
    expect(channel&&channel->target_mode==T::channel&&channel->message.empty()&&
        !channel->target_client_id&&!channel->invoker_uid,"empty message and optional fields");
    const auto server=parse_text_message("notifytextmessage invokerid=1 invokername=x msg=y targetmode=3 future=value");
    expect(server&&server->target_mode==T::server,"server message and unknown field");
    for(const auto wire:{
        "notifytextmessage invokerid=0 invokername=x msg=y targetmode=1",
        "notifytextmessage invokerid=65536 invokername=x msg=y targetmode=1",
        "notifytextmessage invokerid=1 invokername=x msg=y targetmode=4",
        "notifytextmessage invokerid=1 invokername=x msg=y targetmode=1 target=65536",
        "notifytextmessage invokerid=1 invokername=x msg=y targetmode=1 target=2x",
        "notifytextmessage invokerid=1 msg=y targetmode=1",
        "notifytextmessage invokerid=1 invokername=x targetmode=1",
        "notifytextmessage invokerid=1 invokername=x msg=y",
        "notifytextmessage invokerid=1 invokername=x msg=y targetmode=1|msg=z",
        "notifytextmessage invokerid=1 invokername=x msg=y targetmode=1 -foo",
        "notifytextmessage invokerid=1 invokername=x msg=y targetmode=1 msg=z",
        "notifyplugincmd invokerid=1 invokername=x msg=y targetmode=1"})
        expect(!parse_text_message(wire),"invalid typed text message");
}


void typed_client_events()
{
    using K=ClientEventKind;
    const auto enter=parse_client_event(R"(notifycliententerview cfid=0 ctid=18446744073709551615 clid=42 reasonid=0 client_nickname=New\sUser client_unique_identifier=abc=)");
    expect(enter&&enter->kind==K::enter&&enter->client_id==42&&enter->source_channel==0&&
        enter->target_channel==std::numeric_limits<std::uint64_t>::max()&&enter->reason==0&&
        enter->nickname==R"(New\sUser)"&&enter->uid=="abc=","typed enter event");
    const auto move=parse_client_event("notifyclientmoved clid=65535 ctid=42 reasonid=1 invokerid=17 invokername=x");
    expect(move&&move->kind==K::move&&move->client_id==65535&&move->target_channel==42&&
        !move->source_channel&&move->invoker_id==17&&move->invoker_name=="x","typed move event");
    const auto leave=parse_client_event(R"(notifyclientleftview clid=1 cfid=42 ctid=0 reasonid=8 reasonmsg=bye\snow)");
    expect(leave&&leave->kind==K::leave&&leave->target_channel==0&&leave->reason_message==R"(bye\snow)",
        "typed leave event with zero target");
    const auto minimal=parse_client_event("notifyclientleftview clid=2");
    expect(minimal&&!minimal->target_channel&&!minimal->reason,"optional leave metadata");
    for(const auto wire:{
        "notifyclientmoved clid=0 ctid=1",
        "notifyclientmoved clid=65536 ctid=1",
        "notifyclientmoved clid=1",
        "notifycliententerview clid=1",
        "notifyclientmoved clid=1 ctid=18446744073709551616",
        "notifyclientmoved clid=1 ctid=-1",
        "notifyclientmoved clid=1 ctid=2x",
        "notifyclientmoved clid=1 ctid=2 reasonid=2147483648",
        "notifyclientmoved clid=1 ctid=2 invokerid=65536",
        "notifyclientleftview clid=1|clid=2",
        "notifyclientleftview clid=1 -foo",
        "notifyclientupdated clid=1 ctid=2"})
        expect(!parse_client_event(wire),"invalid typed client event");
}


void visible_client_cache()
{
    using R=ClientCacheResult;
    ClientCache<3> cache;
    expect(!cache.begin(0)&&cache.begin(1)&&!cache.begin(2),"cache epoch");
    const auto apply=[&](std::string_view wire){
        const auto event=parse_client_event(wire);
        expect(event.has_value(),"cache fixture event");return cache.apply(1,*event);
    };
    expect(apply("notifycliententerview clid=42 ctid=7")==R::inserted&&
        apply("notifycliententerview clid=1 ctid=8")==R::inserted&&
        apply("notifycliententerview clid=20 ctid=7")==R::inserted&&cache.size()==3,
        "sorted inserts");
    expect(cache.find(1)->channel_id==8&&cache.find(20)->channel_id==7&&
        cache.find(42)->channel_id==7&&!cache.find(2),"binary lookup");
    expect(apply("notifycliententerview clid=42 ctid=7")==R::unchanged&&
        apply("notifyclientmoved clid=1 ctid=7")==R::updated,"duplicate and move");
    expect(apply("notifycliententerview clid=5 ctid=1")==R::capacity&&cache.incomplete()&&
        !cache.find(5)&&cache.size()==3,"capacity no eviction");
    expect(apply("notifyclientleftview clid=20")==R::removed&&
        apply("notifyclientleftview clid=20")==R::unchanged&&
        apply("notifycliententerview clid=5 ctid=1")==R::inserted&&cache.incomplete(),
        "remove and reuse storage, incomplete remains sticky");
    expect(apply("notifyclientmoved clid=99 ctid=9")==R::missing&&!cache.find(99),
        "unknown move does not invent client");
    expect(apply("notifyclientmoved clid=5 ctid=0")==R::invalid&&cache.find(5)->channel_id==1,
        "invalid channel is atomic");
    expect(!cache.unsubscribe(2,7)&&cache.unsubscribe(1,7)==2&&cache.size()==1&&
        cache.find(5).has_value()&&!cache.find(42),"unsubscribe prunes channel");
    expect(!cache.close(2)&&cache.close(1)&&!cache.find(5)&&!cache.begin(1)&&cache.begin(2)&&
        !cache.incomplete()&&cache.size()==0,"new session isolation");
    const auto old=parse_client_event("notifycliententerview clid=1 ctid=2");
    expect(old&&cache.apply(1,*old)==R::stale_epoch&&cache.size()==0,"stale notification");
}



void typed_client_batches()
{
    using K=ClientEventKind;using R=ClientCacheResult;
    std::array<ClientEventView,3> out{};
    expect(parse_client_events(R"(notifycliententerview cfid=0 ctid=7 clid=2 client_nickname=A\sB|clid=1 client_nickname=C)",out)==2&&
        out[0].kind==K::enter&&out[0].client_id==2&&out[0].source_channel==0&&out[0].target_channel==7&&
        out[0].nickname==R"(A\sB)"&&out[1].client_id==1&&out[1].target_channel==7&&out[1].nickname=="C",
        "shared client fields and borrowed names");
    expect(!parse_client_event("notifyclientleftview clid=1|clid=2"),"preserve single-row API");
    expect(!parse_client_events("notifyclientleftview clid=1|clid=0",out)&&
        !parse_client_events("notifyclientleftview clid=1|clid=1",out)&&
        !parse_client_events("notifyclientleftview clid=1|clid=65536",out)&&
        !parse_client_events("notifyclientleftview clid=1|clid=2",std::span{out}.first(1))&&
        out[0].kind==K::enter&&out[0].client_id==2&&out[1].client_id==1,"atomic rejected output");
    ClientCache<3> cache;
    expect(cache.begin(1)&&cache.apply_batch(1,std::span{out}.first(2))==R::inserted&&
        cache.size()==2,"batch inserts");
    expect(parse_client_events("notifyclientmoved ctid=9 clid=1|clid=2",out)==2&&
        cache.apply_batch(2,std::span{out}.first(2))==R::stale_epoch&&
        cache.apply_batch(1,std::span{out}.first(2))==R::updated,"batch moves");
    const auto moved=cache.find(1);
    expect(moved&&moved->channel_id==9,"moved channel");
    expect(parse_client_events("notifyclientmoved ctid=8 clid=1|clid=99",out)==2&&
        cache.apply_batch(1,std::span{out}.first(2))==R::missing&&cache.incomplete()&&
        cache.find(1)&&cache.find(1)->channel_id==moved->channel_id,"rollback on missing client");
    expect(parse_client_events("notifyclientleftview clid=1|clid=2",out)==2&&
        cache.apply_batch(1,std::span{out}.first(2))==R::invalid&&cache.size()==2,"resync required");
    expect(cache.close(1)&&cache.begin(2)&&!cache.incomplete(),"fresh client epoch");
    expect(parse_client_events("notifycliententerview ctid=7 clid=1|clid=2",out)==2&&
        cache.apply_batch(2,std::span{out}.first(2))==R::inserted,"new list");
    expect(parse_client_events("notifycliententerview ctid=7 clid=3|clid=4",out)==2&&
        cache.apply_batch(2,std::span{out}.first(2))==R::capacity&&!cache.find(3)&&
        cache.size()==2&&cache.incomplete(),"capacity rollback");
}

void typed_channel_events()
{
    using K=ChannelEventKind;
    std::array<ChannelEventView,3> out{};
    expect(parse_channel_events(R"(channellist cpid=0 cid=1 channel_order=0 channel_name=Main\sRoom|cid=2 channel_order=1 channel_name=Second)",out)==2&&
        out[0].kind==K::listed&&out[0].channel_id==1&&out[0].parent_id==0&&out[0].order==0&&
        out[0].name==R"(Main\sRoom)"&&out[1].channel_id==2&&out[1].parent_id==0&&out[1].order==1,
        "channel list shared parent and borrowed name");
    expect(parse_channel_events("notifychannelmoved cid=2 cpid=3 order=0",out)==1&&
        out[0].kind==K::moved&&out[0].parent_id==3&&out[0].order==0,"move uses order key");
    expect(parse_channel_events("notifychanneledited cid=2 channel_name=New",out)==1&&
        out[0].kind==K::edited&&out[0].name=="New"&&!out[0].parent_id&&!out[0].order,"partial edit");
    expect(parse_channel_events("notifychannelcreated cid=18446744073709551615 cpid=0 channel_order=0",out)==1&&
        out[0].kind==K::created&&out[0].channel_id==std::numeric_limits<std::uint64_t>::max(),"full channel ID");
    expect(parse_channel_events("notifychannelsubscribed cid=3",out)==1&&out[0].kind==K::subscribed&&
        parse_channel_events("notifychannelunsubscribed cid=3",out)==1&&out[0].kind==K::unsubscribed&&
        parse_channel_events("notifychanneldeleted cid=3",out)==1&&out[0].kind==K::deleted,"simple events");
    expect(parse_channel_events("channellistfinished",out)==1&&out[0].kind==K::list_finished&&
        out[0].channel_id==0,"list completion");
    for(const auto wire:{
        "channellist cid=1 cpid=0 channel_order=0|cid=0 cpid=0 channel_order=1",
        "channellist cid=1 cpid=0 channel_order=0|cid=1 cpid=0 channel_order=0",
        "notifychannelmoved cid=2 cpid=3 channel_order=0",
        "notifychannelmoved cid=2 cpid=2 order=0",
        "notifychannelmoved cid=2 cpid=0 order=2",
        "notifychanneldeleted cid=18446744073709551616",
        "notifychanneldeleted cid=1x",
        "notifychanneldeleted cid=1 -foo",
        "channellistfinished cid=1",
        "notifyclientmoved clid=1 ctid=2"}){
        expect(!parse_channel_events(wire,out)&&out[0].kind==K::list_finished&&out[0].channel_id==0,
            "invalid event leaves output unchanged");
    }
    expect(!parse_channel_events("notifychanneldeleted cid=1|cid=2",std::span{out}.first(1)),
        "insufficient output capacity");
}


void channel_routing_cache()
{
    using R=ChannelCacheResult;
    ChannelCache<3> cache;
    expect(!cache.begin(0)&&cache.begin(1)&&!cache.ready(),"channel epoch");
    const auto apply=[&](std::string_view wire){
        std::array<ChannelEventView,1> events{};
        expect(parse_channel_events(wire,events)==1,"channel cache fixture");
        return cache.apply(1,events[0]);
    };
    expect(apply("channellist cid=2 cpid=1 channel_order=0")==R::inserted&&
        apply("channellist cid=1 cpid=0 channel_order=0")==R::inserted&&
        !cache.ready()&&apply("channellistfinished")==R::finished&&cache.ready(),"out-of-order parent list");
    expect(cache.find(2)->parent==1&&cache.find(1)->parent==0&&!cache.find(0),"routing lookup");
    expect(apply("notifychannelsubscribed cid=2")==R::updated&&cache.find(2)->subscribed&&
        apply("notifychannelsubscribed cid=2")==R::unchanged&&
        apply("notifychannelunsubscribed cid=2")==R::updated&&!cache.find(2)->subscribed,"subscription");
    expect(apply("notifychannelmoved cid=2 cpid=0 order=1")==R::updated&&cache.find(2)->parent==0&&
        apply("notifychannelcreated cid=3 cpid=2 channel_order=0")==R::inserted,"live move and create");
    expect(apply("notifychanneldeleted cid=3")==R::removed&&cache.size()==2,"remove leaf");
    expect(apply("notifychannelmoved cid=1 cpid=2 order=0")==R::updated&&
        apply("notifychannelmoved cid=2 cpid=1 order=0")==R::invalid&&
        !cache.ready()&&cache.incomplete()&&cache.find(2)->parent==0,"cycle rejected and cache invalidated");
    expect(apply("notifychanneldeleted cid=1")==R::invalid,"sticky resync required");
    expect(!cache.close(2)&&cache.close(1)&&cache.begin(2)&&!cache.find(2),"new epoch");
    ChannelEventView old{};old.channel_id=1;old.parent_id=0;
    expect(cache.apply(1,old)==R::stale_epoch&&cache.size()==0,"stale notification");
    ChannelEventView orphan{};orphan.channel_id=9;orphan.parent_id=8;
    expect(cache.apply(2,orphan)==R::inserted,"defer parent check");
    ChannelEventView done{};done.kind=ChannelEventKind::list_finished;
    expect(cache.apply(2,done)==R::invalid&&cache.incomplete()&&!cache.ready(),"missing initial parent");
    ChannelCache<1> tiny;
    expect(tiny.begin(1)&&tiny.apply(1,old)==R::inserted&&tiny.apply(1,done)==R::finished,"tiny cache ready");
    ChannelEventView extra{};extra.kind=ChannelEventKind::created;extra.channel_id=2;extra.parent_id=0;
    expect(tiny.apply(1,extra)==R::capacity&&tiny.size()==1&&tiny.incomplete(),"no silent eviction");
}


void channel_batch_cache()
{
    using R=ChannelCacheResult;
    ChannelCache<3> cache;
    std::array<ChannelEventView,3> events{};
    expect(cache.begin(1)&&
        parse_channel_events("channellist cpid=0 cid=1 channel_order=0|cid=2 channel_order=1",events)==2&&
        cache.apply_batch(1,std::span{events}.first(2))==R::inserted&&cache.size()==2,"atomic list batch");
    expect(parse_channel_events("channellistfinished",events)==1&&
        cache.apply_batch(1,std::span{events}.first(1))==R::finished&&cache.ready(),"batch completion");
    expect(parse_channel_events("notifychannelsubscribed cid=1|cid=9",events)==2&&
        cache.apply_batch(2,std::span{events}.first(2))==R::stale_epoch&&cache.ready()&&
        cache.apply_batch(1,std::span{events}.first(2))==R::missing&&!cache.ready()&&
        !cache.find(1)->subscribed&&cache.size()==2,"atomic rollback and sticky resync");
}

void response_lane()
{
    using P=ResponsePhase;using R=ResponseInput;
    std::array<char,64> body{},wire{};
    CommandResponse lane(body);
    const auto request=lane.prepare("whoami",{},10,0,100,wire);
    expect(request&&request->request.code==1&&lane.phase()==P::reserved&&
        !lane.prepare("whoami",{},11,0,100,wire),"exclusive response lane");
    expect(lane.mark_admitted()&&!lane.cancel_unsent(),"admitted cannot cancel");
    expect(lane.receive("clid=42",10).kind==R::body&&
        lane.receive("notifytextmessage msg=hi",11).kind==R::unrelated&&
        lane.receive("notifyclientinfo clid=7 cid=401 client_away_message",11).kind==R::unrelated,
        "body and notifications; client info cannot become correlated response");
    const auto done=lane.receive("error id=0 msg=ok return_code=1",12);
    expect(done.kind==R::completed&&done.request&&done.request->token==10&&done.body=="clid=42"&&
        done.error&&done.error->ok()&&lane.phase()==P::idle,"correlated body");
    const auto second=lane.prepare("whoami",{},20,13,10,wire);
    expect(second&&second->request.code==2&&lane.mark_admitted(),"next request");
    expect(lane.receive("error id=1 msg=fail",14).kind==R::unsolicited,"unsolicited error");
    expect(lane.expire(23)->token==20&&lane.phase()==P::desynchronized&&
        !lane.prepare("whoami",{},30,24,10,wire),"timeout isolates late body");
    expect(lane.receive("clid=old",24).kind==R::desynchronized,"late response refused");
    (void)lane.reset_disconnected();
    expect(lane.prepare("whoami",{},30,0,10,wire).has_value()&&
        lane.cancel_unsent()->token==30,"cancel unsent");
    expect(lane.prepare("whoami",{},40,0,10,wire).has_value()&&lane.mark_admitted()&&
        lane.receive("x=1",1).kind==R::body&&lane.receive("x=2",2).kind==R::desynchronized,
        "multiple body records fail closed");
    (void)lane.reset_disconnected();
    expect(lane.prepare("whoami",{},50,0,10,wire).has_value()&&lane.mark_admitted(),"reset");
    const auto mismatch=lane.receive("error id=0 msg=ok return_code=9",1);
    expect(mismatch.kind==R::desynchronized&&mismatch.request&&mismatch.request->token==50,
        "wrong terminal code cannot complete another request");
}
void exercise()
{
    std::array<char,256> out{},decoded{};
    const std::string_view value="a\\b/c d|e\f\n\r\t\v";
    const std::string_view escaped=R"(a\\b\/c\sd\pe\f\n\r\t\v)";
    const auto n=escape_command_value(value,out);
    expect(n&&std::string_view(out.data(),*n)==escaped,"managed escaping table");
    const auto m=unescape_command_value(escaped,decoded);
    expect(m&&std::string_view(decoded.data(),*m)==value,"roundtrip");
    const std::string_view utf8="\xd8\xb3\xd9\x84\xd8\xa7\xd9\x85";
    expect(escape_command_value(utf8,out)==utf8.size()&&
        std::string_view(out.data(),utf8.size())==utf8,"UTF-8 byte preservation");
    out.fill('x');const auto canary=out;
    expect(!escape_command_value(value,std::span{out}.first(1))&&out==canary,"short output");
    expect(!escape_command_value(std::string_view("a\0b",3),out)&&out==canary,"NUL rejected");
    expect(!escape_command_value("\x01",out)&&out==canary,"control rejected");
    expect(!unescape_command_value(R"(x\q)",out)&&out==canary,"unknown escape");
    expect(!unescape_command_value("x\\",out)&&out==canary,"trailing slash");
    expect(!unescape_command_value("x\n",out)&&out==canary,"raw newline rejected");
    const std::array<CommandField,4> fields{{{"alpha","AQIDBA=="},{"omega","A/B+C="},{"ot","1"},{"ip",""}}};
    const auto size=build_command_text("clientinitiv",fields,out);
    expect(size&&std::string_view(out.data(),*size)==R"(clientinitiv alpha=AQIDBA== omega=A\/B+C= ot=1 ip=)",
        "clientinitiv managed form");
    const std::array<CommandField,2> injected{{{"msg","a b|c\n"},{"targetmode","1"}}};
    const auto safe=build_command_text("sendtextmessage",injected,out);
    expect(safe&&std::string_view(out.data(),*safe)==R"(sendtextmessage msg=a\sb\pc\n targetmode=1)",
        "escape separators");
    out.fill('x');
    const std::array<CommandField,1> bad_key{{{"a=b","x"}}};
    const std::array<CommandField,2> duplicate{{{"msg","a"},{"msg","b"}}};
    expect(!build_command_text("bad command",fields,out)&&out==canary,"invalid name");
    expect(!build_command_text("cmd",bad_key,out)&&out==canary,"invalid key");
    expect(!build_command_text("cmd",duplicate,out)&&out==canary,"duplicate key");
    expect(!build_command_text("clientinitiv",fields,std::span{out}.first(4))&&out==canary,
        "atomic short command");
    std::array<CommandField,command_field_limit+1> many{};
    expect(!build_command_text("cmd",many,out),"too many fields");
    expect(build_command_text("whoami",{},out)==6,"empty parameter list");
}
void channel_snapshot()
{
    const std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    ResponseResult result{ResponseInput::completed,CommandRequest{1,7,100},CommandErrorView{}};
    result.body="cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA= client_base64HashClientUID=opaque";
    using I=ChannelSnapshotIssue;
    static_assert(static_cast<unsigned>(I::empty_body)==7&&static_cast<unsigned>(I::uid_mismatch)==14);
    expect(verify_self_channel_snapshot(result,7,42,uid,7)&&
        inspect_self_channel_snapshot(result,7,42,uid,7)==I::none,"correlated self channel snapshot");
    expect(inspect_self_channel_snapshot(result,8,42,uid,7)==I::token_mismatch&&
        inspect_self_channel_snapshot(result,7,43,uid,7)==I::wrong_channel&&
        inspect_self_channel_snapshot(result,7,42,"BBBBBBBBBBBBBBBBBBBBBBBBBBB=",7)==I::uid_mismatch,
        "distinct redacted mismatch reasons");
    expect(!verify_self_channel_snapshot(result,8,42,uid,7)&&
        !verify_self_channel_snapshot(result,7,43,uid,7)&&
        !verify_self_channel_snapshot(result,7,42,"BBBBBBBBBBBBBBBBBBBBBBBBBBB=",7),
        "wrong token, channel or identity cannot verify");
    result.body={};
    expect(inspect_self_channel_snapshot(result,7,42,uid,7)==I::empty_body&&
        !verify_self_channel_snapshot(result,7,42,uid,7),"empty response cannot verify");
    result.body="client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    expect(inspect_self_channel_snapshot(result,7,42,uid,7)==I::missing_channel,"missing channel reason");
    result.body="cid=0 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    expect(inspect_self_channel_snapshot(result,7,42,uid,7)==I::invalid_channel,"invalid channel reason");
    result.body="cid=42";
    expect(!verify_self_channel_snapshot(result,7,42,uid,7)&&
        inspect_self_channel_snapshot(result,7,42,uid,7)==I::missing_uid,"missing UID rejected");
    result.body="clid=8 cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    expect(inspect_self_channel_snapshot(result,7,42,uid,7)==I::client_id_mismatch,
        "an echoed client id must match the authenticated session");
    result.body="clid=7x cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    expect(inspect_self_channel_snapshot(result,7,42,uid,7)==I::client_id_mismatch,
        "an echoed client id must be a complete decimal value");
    result.body="cid=42 cid=43 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    expect(!verify_self_channel_snapshot(result,7,42,uid,7)&&
        inspect_self_channel_snapshot(result,7,42,uid,7)==I::invalid_syntax,"duplicate channel rejected");
    result.body="cid=42|client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    expect(!verify_self_channel_snapshot(result,7,42,uid,7)&&
        inspect_self_channel_snapshot(result,7,42,uid,7)==I::row_shape,"multirow response rejected");
    result.body="cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    result.error->id=1;
    expect(!verify_self_channel_snapshot(result,7,42,uid,7)&&
        inspect_self_channel_snapshot(result,7,42,uid,7)==I::server_error,"error response rejected");
    ParsedCommandText parsed{};
    expect(!parse_command_text("cid=42 UnknownKey=x",CommandTextKind::response,parsed)&&
        !parse_command_text("clientinfo client_base64HashClientUID=x",CommandTextKind::named,parsed),
        "mixed-case exception scoped to exact response key");
    expect(classify_incoming_command("notifyclientinfo clid=7 client_base64HashClientUID=opaque",parsed).kind==
        IncomingCommandKind::unknown_notification&&
        classify_incoming_command("notifyexample client_base64HashClientUID=opaque",parsed).kind==
        IncomingCommandKind::invalid,"mixed-case ClientInfo field allowed only on its server response");
}
void clientinfo_response_lane()
{
    using R=ResponseInput;
    const std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    const std::string_view info=
        "notifyclientinfo clid=7 cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA= "
        "client_away_message client_base64HashClientUID=opaque";
    const std::array<CommandField,1> fields{{{"clid","7"}}};
    std::array<char,256> body{},wire{};
    CommandResponse lane(body);
    expect(lane.receive(info,0).kind==R::unrelated,"unsolicited clientinfo is unrelated");
    const auto request=lane.prepare("clientinfo",fields,7,0,100,wire);
    expect(request&&request->request.code==1&&lane.receive(info,0).kind==R::unrelated&&
        lane.mark_admitted(),"only an admitted clientinfo query can take a notification row");
    expect(lane.receive("notifyclientinfo clid=8 cid=42",1).kind==R::unrelated&&
        lane.receive("notifyclientinfo clid=7 cid=42 return_code=1",1).kind==R::unrelated&&
        lane.receive("notifyclientinfo clid=7 cid=42|clid=8",1).kind==R::unrelated,
        "ignore other clients, unexpected tags and multirow notifications");
    const auto partial=lane.receive(info,2);
    expect(partial.kind==R::body&&!partial.request&&partial.body.empty(),
        "notification alone never completes the request");
    const auto done=lane.receive("error id=0 msg=ok return_code=1",3);
    expect(verify_self_channel_snapshot(done,7,42,uid,7)&&
        !verify_self_channel_snapshot(done,7,43,uid,7)&&
        !verify_self_channel_snapshot(done,7,42,"BBBBBBBBBBBBBBBBBBBBBBBBBBB=",7),
        "TeaSpeak row and tagged completion still require the expected channel and UID");
    expect(lane.receive(info,4).kind==R::unrelated,"late clientinfo cannot start another response");

    expect(lane.prepare("clientinfo",fields,8,4,100,wire).has_value()&&lane.mark_admitted()&&
        lane.receive(info,5).kind==R::body,"second clientinfo query");
    const auto wrong_code=lane.receive("error id=0 msg=ok return_code=1",6);
    expect(wrong_code.kind==R::desynchronized&&wrong_code.body.empty(),
        "wrong terminal code cannot verify a TeaSpeak row");

    (void)lane.reset_disconnected();
    expect(lane.prepare("clientinfo",fields,9,0,100,wire).has_value()&&lane.mark_admitted()&&
        lane.receive(info,1).kind==R::body&&
        lane.receive("clid=7 cid=42",2).kind==R::desynchronized,
        "multiple candidate rows fail closed");

    (void)lane.reset_disconnected();
    expect(lane.prepare("clientinfo",fields,10,0,100,wire).has_value()&&lane.mark_admitted()&&
        lane.receive(info,1).kind==R::body,"stage a row followed by server rejection");
    const auto denied=lane.receive("error id=1 msg=denied return_code=1",2);
    expect(denied.kind==R::completed&&denied.body.empty()&&
        !verify_self_channel_snapshot(denied,10,42,uid,7),"server rejection discards the row");
}
void clientinfo_notification_shape()
{
    const std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    const auto inspect=[&](std::string_view wire){
        return inspect_clientinfo_notification_shape(wire,7,42,uid);
    };
    expect(inspect("notifyclientinfo clid=7 cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA= client_away_message")==255,
        "single self notification shape");
    expect(inspect("notifyclientinfo clid=9 cid=43 client_unique_identifier=BBBBBBBBBBBBBBBBBBBBBBBBBBB=")==87,
        "other client/channel/UID never marked matching");
    expect(inspect("notifyclientinfo clid=7 ctid=42 client_channel_id=42 return_code=1")==7951,
        "alternate fields reported without granting proof");
    expect(inspect("notifyclientinfo clid=7 clid=7")==0&&
        inspect("notifyclientinfo clid=7|clid=9")==1&&
        inspect("notifyclientmoved clid=7 ctid=42")==0,"invalid or different notification");
}
void channel_playback_guard()
{
    const std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    ResponseResult result{ResponseInput::completed,CommandRequest{1,7,100},CommandErrorView{}};
    result.body="cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    ChannelPlaybackGuard guard;
    expect(!guard.permits(1)&&!guard.begin(1,7,0,7,uid),"no implicit authorization");
    expect(guard.begin(1,7,42,7,uid)&&!guard.permits(1),"snapshot required");
    expect(guard.observe(1,"notifycliententerview clid=7 ctid=42")&&
        guard.observe(1,"notifyclientmoved clid=9 ctid=50")&&!guard.permits(1),
        "notifications alone cannot grant permission");
    expect(guard.confirm_snapshot(1,result)&&guard.permits(1)&&!guard.permits(2),
        "snapshot bound to current epoch");
    expect(guard.observe(1,"notifyclientmoved clid=9 ctid=42")&&guard.permits(1),
        "other client move has no effect");
    expect(!guard.observe(1,"  notifyclientmoved clid=7 ctid=43")&&!guard.permits(1)&&
        !guard.confirm_snapshot(1,result),"self move revokes without automatic recovery");
    expect(guard.begin(2,7,42,7,uid)&&!guard.permits(2)&&
        !guard.confirm_snapshot(1,result)&&guard.confirm_snapshot(2,result),
        "new epoch needs its own snapshot");
    expect(!guard.observe(1,"notifyclientleftview clid=7")&&guard.permits(2),
        "stale epoch cannot revoke current session");
    expect(!guard.observe(2,"notifyclientleftview clid=7")&&!guard.permits(2),
        "self leave revokes");
    expect(guard.begin(3,7,42,7,uid)&&
        !guard.observe(3,"notifycliententerview clid=7 ctid=43")&&!guard.confirm_snapshot(3,result),
        "wrong initial channel fails closed");
    expect(guard.begin(4,7,42,7,uid)&&guard.confirm_snapshot(4,result)&&
        !guard.observe(4,"notifychanneldeleted cid=42")&&!guard.permits(4),
        "approved channel deletion revokes");
    expect(guard.begin(5,7,42,7,uid)&&
        !guard.observe(5,"notifyclientmoved clid=7 ctid=invalid")&&!guard.permits(5),
        "malformed relevant notification revokes");
    expect(guard.begin(6,7,42,7,uid)&&guard.confirm_snapshot(6,result),"last snapshot");
    guard.close(6);
    expect(!guard.permits(6)&&!guard.begin(6,7,42,7,uid),"closed epoch cannot be reused");
}
}
int main(){try{clientinfo_response_lane();clientinfo_notification_shape();channel_playback_guard();channel_snapshot();utf8();parsing();multi_serialization();client_commands();command_errors();shared_rows();notification_classification();request_tracking();client_lifecycle();notification_dispatch();typed_text_messages();typed_client_events();visible_client_cache();typed_client_batches();typed_channel_events();channel_routing_cache();channel_batch_cache();response_lane();exercise();std::cout<<"mssv command text tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
