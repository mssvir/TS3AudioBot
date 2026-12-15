// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_NOTIFICATION_DISPATCH_H
#define MSSV_TS_NOTIFICATION_DISPATCH_H
#include "mssv/ts_notification.h"

namespace mssv::ts {
// A single registered handler per known notification. The handler must
// perform typed schema validation and return false without side effects
// on rejection. No retention of borrowed views, no throw or re-entry.
// Owner performs endpoint, session, authentication and replay checks
// before dispatch. Errors/responses never enter this notification path.
using NotificationHandler=bool(*)(void*,NotificationKind,const ParsedCommandText&) noexcept;
enum class DispatchResult { invalid,unknown,not_notification,unhandled,rejected,handled };
class NotificationDispatcher final {
public:
    [[nodiscard]] bool bind(NotificationKind kind,NotificationHandler fn,void* context) noexcept
    {
        const auto i=index(kind);
        if(!i||!fn||handlers_[*i].fn)return false;
        handlers_[*i]={fn,context};return true;
    }
    [[nodiscard]] bool unbind(NotificationKind kind) noexcept
    {
        const auto i=index(kind);
        if(!i||!handlers_[*i].fn)return false;
        handlers_[*i]={};return true;
    }
    void clear() noexcept {handlers_={};}
    [[nodiscard]] DispatchResult dispatch(std::string_view wire) const noexcept
    {
        ParsedCommandText parsed{};
        const auto classified=classify_incoming_command(wire,parsed);
        switch(classified.kind){
        case IncomingCommandKind::invalid:return DispatchResult::invalid;
        case IncomingCommandKind::unknown_notification:return DispatchResult::unknown;
        case IncomingCommandKind::response:
        case IncomingCommandKind::command_error:return DispatchResult::not_notification;
        case IncomingCommandKind::notification:break;
        }
        const auto i=index(classified.notification);
        if(!i||!handlers_[*i].fn)return DispatchResult::unhandled;
        const auto handler=handlers_[*i];
        return handler.fn(handler.context,classified.notification,parsed)?
            DispatchResult::handled:DispatchResult::rejected;
    }
private:
    struct Slot {NotificationHandler fn=nullptr;void* context=nullptr;};
    static constexpr std::size_t count=notification_names.size()+1;
    static_assert(static_cast<std::size_t>(NotificationKind::TokenUsed)+1==count);
    [[nodiscard]] static std::optional<std::size_t> index(NotificationKind kind) noexcept
    {
        const auto i=static_cast<std::size_t>(kind);
        if(i==0||i>=count||kind==NotificationKind::CommandError)return std::nullopt;
        return i;
    }
    std::array<Slot,count> handlers_{};
};
} // namespace mssv::ts
#endif
