#include "notice.h"
#include "shared/i18n.h"
#include "shared/log.h"

namespace mt::tools {

Json noticeFor(std::string_view action, const web::Outcome& outcome) {
    std::string body;
    if (outcome.ok) {
        const auto& key = outcome.data["message"].asString();
        if (key.empty()) return {};
        body = tr(key);
        if (const auto place = body.find("%1"); place != body.npos) body.replace(place, 2, outcome.data["value"].asString());
    } else {
        body = tr(outcome.key);
        if (body == outcome.key) body = tr("tools.error.failed");
        if (!outcome.detail.empty()) body += " (" + outcome.detail + ")";
    }
    return Json::Object{{"title", tr("action." + std::string(action))}, {"message", std::move(body)}, {"error", !outcome.ok}};
}

Delivery deliverAlarms(const AlarmCall& alarm, const CoreCall& core) {
    constexpr int rounds = 8;
    const auto state = core("alarm_state", Json::Object{});
    if (!state.ok || !state.payload["ready"].asBool()) return Delivery::Waiting;
    const bool first = state.payload["attempt"].asInt() <= 1;
    auto shown = state.payload["shown"].asArray();
    for (int round = 0; round < rounds; ++round) {
        const auto outcome = alarm(Json::Object{{"shown", shown}});
        const bool saved = outcome.ok && outcome.data["saved"].asBool();
        if (!saved && first && !round) logEvent(outcome.ok ? "helpers.alarms_unwritable" : outcome.key, 0);
        if (!outcome.ok) return Delivery::Failed;
        auto notice = noticeFor(outcome.data["action"].asString(), outcome);
        if (notice.isNull()) {
            if (!saved) return Delivery::Failed;
            core("alarms_changed", Json::Object{});
            return Delivery::Done;
        }
        const auto& keys = outcome.data["alarms"];
        notice["alarms"] = keys;
        if (!core("notify", notice).ok) return Delivery::Waiting;
        shown.insert(shown.end(), keys.asArray().begin(), keys.asArray().end());
    }
    return Delivery::Failed;
}

}
