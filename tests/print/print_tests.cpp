#include "print/print.h"

#include <windows.h>

#include <cstdio>
#include <format>
#include <fstream>
#include <iterator>
#include <string>

#include "test.h"

namespace {

using namespace std::chrono_literals;

class Folder {
public:
    Folder() : path_(std::filesystem::temp_directory_path() / std::format(L"multitool-print-test-{}-{}", GetCurrentProcessId(), GetTickCount64())) {
        std::filesystem::create_directories(path_);
    }
    ~Folder() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    std::filesystem::path write(const wchar_t* name, std::string_view text) const {
        std::ofstream(path_ / name, std::ios::binary) << text;
        return path_ / name;
    }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

std::string read(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

size_t profiles() {
    size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::temp_directory_path())) {
        count += entry.path().filename().wstring().starts_with(L"MultiTool-print-");
    }
    return count;
}

size_t pages(const std::string& pdf) {
    size_t count = 0;
    for (size_t at = 0; (at = pdf.find("/Type /Page", at)) != std::string::npos; at += 11) count += pdf.compare(at + 11, 1, "s") != 0;
    return count;
}

}

MT_TEST(a_page_with_russian_text_becomes_a_pdf_with_real_pages) {
    const Folder folder;
    const auto before = profiles();
    folder.write(L"page.html", "<!doctype html><meta charset=utf-8><h1>Привет, документ</h1><p style='break-after:page'>Первая</p><p>Вторая</p>");
    const auto pdf = folder.path() / L"готово.pdf";
    const auto result = mt::printToPdf(folder.path(), L"page.html", pdf, {}, 60s);
    if (!result.ok()) std::printf("print: %s %s\n", result.errorKey.c_str(), result.detail.c_str());
    MT_CHECK(result.ok());
    const auto bytes = read(pdf);
    MT_CHECK(bytes.starts_with("%PDF-"));
    MT_EQ(pages(bytes), size_t{2});
    MT_CHECK(bytes.find("/FontFile2") != std::string::npos);
    MT_EQ(profiles(), before);
}

MT_TEST(scripts_and_frames_in_a_document_do_not_run) {
    const Folder folder;
    folder.write(L"other.html", "<p style='break-after:page'>a</p><p style='break-after:page'>b</p><p>c</p>");
    folder.write(L"page.html", "<!doctype html><p>one</p><script>for(let i=0;i<5;i++)document.body.innerHTML+='<p style=\"break-before:page\">x</p>'</script>"
        "<meta http-equiv=refresh content='0;url=https://example.com/'><iframe src=other.html></iframe>");
    const auto pdf = folder.path() / L"out.pdf";
    const auto result = mt::printToPdf(folder.path(), L"page.html", pdf, {}, 60s);
    MT_CHECK(result.ok());
    MT_EQ(pages(read(pdf)), size_t{1});
}

MT_TEST(a_missing_page_is_an_error_and_leaves_no_file) {
    const Folder folder;
    const auto pdf = folder.path() / L"out.pdf";
    const auto result = mt::printToPdf(folder.path(), L"absent.html", pdf, {}, 60s);
    MT_EQ(result.errorKey, "error.print.page");
    MT_CHECK(!std::filesystem::exists(pdf));
}

MT_TEST(printing_can_be_cancelled_and_has_a_deadline) {
    const Folder folder;
    folder.write(L"page.html", "<p>text</p>");
    std::stop_source stop;
    stop.request_stop();
    const auto pdf = folder.path() / L"out.pdf";
    MT_EQ(mt::printToPdf(folder.path(), L"page.html", pdf, {}, 60s, stop.get_token()).errorKey, "error.cancelled");
    MT_EQ(mt::printToPdf(folder.path(), L"page.html", pdf, {}, 0ms).errorKey, "error.print.timeout");
    MT_CHECK(!std::filesystem::exists(pdf));
}
