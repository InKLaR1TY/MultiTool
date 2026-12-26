#include "currency.h"

#include "shared/paths.h"

#include <winhttp.h>

#include <algorithm>

namespace mt::helpers {
namespace {

constexpr std::size_t answerLimit = 2 * 1024 * 1024;
constexpr std::int64_t day = 24 * 60 * 60;

struct Handle {
    HINTERNET value = nullptr;
    ~Handle() { if (value) WinHttpCloseHandle(value); }
};

[[noreturn]] void failed(std::string_view step) {
    throw web::ToolError("network", std::string(step) + " " + std::to_string(GetLastError()));
}

std::string download(std::stop_token stop) {
    Handle session{WinHttpOpen(L"MultiTool", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)};
    if (!session.value) failed("open");
    WinHttpSetTimeouts(session.value, 8000, 8000, 10000, 10000);
    Handle connection{WinHttpConnect(session.value, L"www.cbr.ru", INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.value) failed("connect");
    Handle request{WinHttpOpenRequest(connection.value, L"GET", L"/scripts/XML_daily.asp", nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE)};
    if (!request.value) failed("request");
    if (!WinHttpSendRequest(request.value, nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request.value, nullptr)) failed("send");
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
    if (status != 200) throw web::ToolError("network", "HTTP " + std::to_string(status));
    std::string answer;
    char buffer[16384];
    for (;;) {
        if (stop.stop_requested()) throw web::ToolError("tools.error.cancelled");
        DWORD count = 0;
        if (!WinHttpReadData(request.value, buffer, sizeof(buffer), &count)) failed("read");
        if (!count) return answer;
        answer.append(buffer, count);
        if (answer.size() > answerLimit) throw web::ToolError("answer");
    }
}

std::string_view between(std::string_view text, std::string_view open, std::string_view close) {
    const auto start = text.find(open);
    if (start == std::string_view::npos) return {};
    text.remove_prefix(start + open.size());
    const auto end = text.find(close);
    return end == std::string_view::npos ? std::string_view{} : text.substr(0, end);
}

bool digits(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
}

std::string fromWindows(std::string_view text) {
    std::wstring result(text.size(), L'\0');
    result.resize(MultiByteToWideChar(1251, 0, text.data(), static_cast<int>(text.size()), result.data(), static_cast<int>(result.size())));
    return narrow(result);
}

std::filesystem::path cacheFile() { return localDataDir() / L"currency.json"; }

std::optional<Json> cached() {
    const auto bytes = readFile(cacheFile());
    if (!bytes) return std::nullopt;
    auto root = parseJson(*bytes);
    if (!root || !root->isObject() || !(*root)["rates"].isArray() || (*root)["rates"].asArray().empty() || (*root)["date"].asString().size() != 10) return std::nullopt;
    return root;
}

Json rates(const Json& input, web::Call& call) {
    auto known = cached();
    const auto now = unixNow();
    if (known) {
        const auto age = now - (*known)["fetched"].asInt();
        if (!input["refresh"].asBool() && age >= 0 && age < day) return std::move(*known);
    }
    try {
        auto fresh = parseRates(ratesSource()(call.stop));
        if (!fresh) throw web::ToolError("answer");
        (*fresh)["fetched"] = now;
        std::error_code error;
        std::filesystem::create_directories(localDataDir(), error);
        writeFileAtomic(cacheFile(), dumpJson(*fresh), nullptr);
        return std::move(*fresh);
    } catch (const web::ToolError& error) {
        if (!known || error.key == "tools.error.cancelled") throw;
        (*known)["problem"] = error.key;
        return std::move(*known);
    }
}

}

std::function<std::string(std::stop_token stop)>& ratesSource() {
    static std::function<std::string(std::stop_token)> source = download;
    return source;
}

std::optional<Json> parseRates(std::string_view xml) {
    const auto head = between(xml, "<ValCurs", ">");
    const auto date = between(head, "Date=\"", "\"");
    if (date.size() != 10 || date[2] != '.' || date[5] != '.' || !digits(date.substr(0, 2)) || !digits(date.substr(3, 2)) || !digits(date.substr(6))) return std::nullopt;
    Json::Array list;
    for (auto at = xml.find("<Valute "); at != std::string_view::npos && list.size() < 300; at = xml.find("<Valute ", at + 1)) {
        const auto item = xml.substr(at, std::min(xml.find("</Valute>", at), xml.size()) - at);
        const auto code = between(item, "<CharCode>", "</CharCode>");
        const auto nominal = between(item, "<Nominal>", "</Nominal>");
        const auto name = between(item, "<Name>", "</Name>");
        std::string value(between(item, "<Value>", "</Value>"));
        std::ranges::replace(value, ',', '.');
        const auto point = std::min(value.find('.'), value.size());
        const bool number = value.size() < 24 && digits(std::string_view(value).substr(0, point)) && (point == value.size() || digits(std::string_view(value).substr(point + 1))) && value.find_first_of("123456789") != std::string::npos;
        const bool letters = code.size() == 3 && std::ranges::all_of(code, [](char c) { return c >= 'A' && c <= 'Z'; });
        if (!letters || !number || nominal.size() > 9 || !digits(nominal) || nominal.find_first_not_of('0') == std::string_view::npos || name.size() > 200) continue;
        list.push_back(Json::Object{{"code", code}, {"name", fromWindows(name)}, {"nominal", nominal}, {"value", std::move(value)}});
    }
    if (list.empty()) return std::nullopt;
    return Json::Object{{"date", std::string(date.substr(6)) + "-" + std::string(date.substr(3, 2)) + "-" + std::string(date.substr(0, 2))}, {"rates", std::move(list)}};
}

void addCurrency(web::Module& module) { module.operations["help.currency.rates"] = rates; }

}
