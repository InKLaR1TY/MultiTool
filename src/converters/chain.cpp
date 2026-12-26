#include "chain.h"

#include "automation/run.h"
#include "parts.h"
#include "shared/i18n.h"
#include "shared/strings.h"

#include <algorithm>
#include <memory>

namespace mt::converters {
namespace {

using Path = std::filesystem::path;

struct Item {
    Path file;
    std::wstring stem;
};

std::string stepName(std::size_t index, const ChainStep& step) {
    return std::to_string(index + 1) + ". " + tr("action." + step.action);
}

std::wstring safeName(std::string_view title) {
    auto name = utf8ToWide(title).value_or(L"");
    std::erase_if(name, [](wchar_t ch) { return ch < 32 || std::wstring_view(L"\\/:*?\"<>|").find(ch) != std::wstring_view::npos; });
    if (name.size() > 60) name.resize(60);
    while (!name.empty() && (name.back() == L' ' || name.back() == L'.')) name.pop_back();
    return name;
}

bool folder(const Path& path) {
    std::error_code error;
    return std::filesystem::is_directory(path, error);
}

std::vector<Path> filesIn(const Path& path) {
    std::vector<Path> found;
    std::error_code error;
    if (!folder(path)) return {path};
    for (std::filesystem::recursive_directory_iterator at(path, error), end; !error && at != end; at.increment(error))
        if (at->is_regular_file(error)) found.push_back(at->path());
    std::ranges::sort(found);
    return found;
}

class Run {
public:
    Run(const Chain& chain, const ActionRegistry& registry, const ActionContext& context, const Path& work)
        : chain_(chain), registry_(registry), context_(context), work_(work) {
        for (const auto& file : context.files) {
            const auto full = std::filesystem::absolute(file);
            items_.push_back({full, folder(full) ? full.filename().native() : full.stem().native()});
        }
    }

    ActionResult go() {
        for (index_ = 0; index_ < chain_.steps.size(); ++index_) {
            if (!step()) return std::move(failure_);
        }
        return place();
    }

private:
    bool stop(ActionResult result) {
        failure_ = std::move(result);
        return false;
    }

    std::optional<std::vector<Item>> call(const std::vector<Item>& items, std::size_t part, std::size_t parts, const std::wstring& stem) {
        const auto& step = chain_.steps[index_];
        const auto place = work_ / (std::to_wstring(index_ + 1) + L"-" + std::to_wstring(part)) / (stem.empty() ? L"files" : stem);
        std::error_code error;
        std::filesystem::create_directories(place, error);
        if (error) {
            stop(toolFailed("error.convert.output", std::to_string(error.value())));
            return std::nullopt;
        }
        ActionContext context;
        context.kind = ContextKind::Files;
        context.stop = context_.stop;
        context.outputDirectory = place;
        for (const auto& item : items) context.files.push_back(item.file.native());
        if (context_.progress) context.progress = [&, part, parts](const ActionProgress& progress) {
            const auto whole = static_cast<double>(chain_.steps.size());
            const auto inside = (static_cast<double>(part) + progress.fraction.value_or(0)) / static_cast<double>(parts);
            context_.progress({(static_cast<double>(index_) + inside) / whole, {}, {}});
        };
        auto done = registry_.run(step.action, context, step.params);
        if (done.cancelled || context_.stop.stop_requested()) {
            stop({false, {}, {}, {}, {}, {}, true});
            return std::nullopt;
        }
        if (!done.ok) {
            broken_ = toolFailed(done.errorKey.empty() ? "error.convert.unexpected" : done.errorKey, done.errorDetail);
            return std::nullopt;
        }
        std::ranges::move(done.notices, std::back_inserter(notices_));
        std::vector<Item> made;
        const bool single = items.size() == 1 && done.outputs.size() == 1;
        for (const auto& output : done.outputs) {
            if (folder(output) && !last() && chain_.steps[index_ + 1].action != "archive.create") {
                for (const auto& file : filesIn(output)) made.push_back({file, stem + L" - " + file.stem().native()});
            } else made.push_back({output, single ? stem : folder(output) ? output.filename().native() : output.stem().native()});
        }
        return made;
    }

    bool ours(const Path& file) const { return extendedPath(file).native().starts_with(work_.native() + L"\\"); }

    bool last() const { return index_ + 1 == chain_.steps.size(); }

    bool step() {
        const auto& current = chain_.steps[index_];
        const auto* info = registry_.find(current.action);
        if (!info || !chainStepAllowed(*info, ContextKind::Files)) return stop(toolFailed("automation.error.step_unknown", tr("action." + current.action)));
        std::vector<Item> next;
        if (info->batch == "all") {
            const auto parent = Path(context_.files.front()).parent_path().filename().native();
            const auto named = items_.size() == 1 ? items_.front().stem : parent.empty() ? L"files" : parent;
            const auto gathered = gather(items_);
            if (!gathered) return false;
            auto made = call(*gathered, 0, 1, named);
            if (!made) return failure_.cancelled || !failure_.errorKey.empty() ? false : stop(named_(std::move(broken_)));
            if (made->size() == 1) made->front().stem = named;
            next = std::move(*made);
        } else {
            for (std::size_t part = 0; part < items_.size(); ++part) {
                const auto& item = items_[part];
                if (current.action == "file.convert" && detectFormat(item.file) == current.params["to"].asString()) {
                    next.push_back(item);
                    continue;
                }
                auto made = call({item}, part, items_.size(), item.stem);
                if (made) std::ranges::move(*made, std::back_inserter(next));
                else if (failure_.cancelled || !failure_.errorKey.empty()) return false;
                else {
                    auto problem = named_(std::move(broken_));
                    if (items_.size() == 1) return stop(std::move(problem));
                    lost_.push_back({"automation.chain.lost", wideToUtf8(item.stem).value_or("") + " (" + problem.errorDetail + ")"});
                    lastProblem_ = std::move(problem);
                }
            }
        }
        if (next.empty()) return stop(lost_.empty() ? named_(toolFailed("automation.error.step_empty")) : std::move(lastProblem_));
        items_ = std::move(next);
        return true;
    }

    std::optional<std::vector<Item>> gather(const std::vector<Item>& items) {
        if (index_ == 0) return items;
        const auto place = work_ / (std::to_wstring(index_ + 1) + L"-in");
        std::error_code error;
        std::filesystem::create_directories(place, error);
        std::vector<Item> gathered;
        for (const auto& item : items) {
            const auto extension = folder(item.file) ? std::wstring{} : item.file.extension().native();
            const auto target = freePath(place / (item.stem + extension));
            if (error || target.empty()) {
                stop(toolFailed("error.convert.output"));
                return std::nullopt;
            }
            if (ours(item.file)) std::filesystem::rename(item.file, target, error);
            else std::filesystem::copy(item.file, target, std::filesystem::copy_options::recursive, error);
            if (error) {
                stop(toolFailed("error.convert.output", std::to_string(error.value())));
                return std::nullopt;
            }
            gathered.push_back({target, target.stem().native()});
        }
        return gathered;
    }

    ActionResult named_(ActionResult result) const {
        result.errorDetail = stepName(index_, chain_.steps[index_]) + ": " + tr(result.errorKey) +
            (result.errorDetail.empty() ? "" : " (" + result.errorDetail + ")");
        result.errorKey = "automation.error.step";
        return result;
    }

    ActionResult place() {
        const auto target = outputFolder(context_);
        std::vector<Path> outputs;
        for (const auto& item : items_) {
            if (!ours(item.file)) continue;
            const auto extension = folder(item.file) ? std::wstring{} : item.file.extension().native();
            auto wanted = target / (item.stem + extension);
            if (GetFileAttributesW(wanted.c_str()) != INVALID_FILE_ATTRIBUTES) wanted = target / (item.stem + L" - " + safeName(chain_.title) + extension);
            auto placed = moveTo(item.file, wanted);
            if (placed.empty()) {
                std::error_code error;
                for (const auto& made : outputs) std::filesystem::remove_all(made, error);
                return toolFailed("error.convert.output", std::to_string(GetLastError()));
            }
            outputs.push_back(std::move(placed));
        }
        if (outputs.empty()) return toolFailed("automation.error.nothing");
        auto result = toolDone(std::move(outputs));
        if (lost_.size() == 1) result.notices.push_back(lost_.front());
        else if (!lost_.empty()) result.notices.push_back({"automation.chain.lost_many", std::to_string(lost_.size()) + ": " + lost_.front().detail});
        std::ranges::move(notices_, std::back_inserter(result.notices));
        return result;
    }

    const Chain& chain_;
    const ActionRegistry& registry_;
    const ActionContext& context_;
    const Path& work_;
    std::vector<Item> items_;
    std::vector<Notice> notices_, lost_;
    ActionResult failure_, broken_, lastProblem_;
    std::size_t index_ = 0;
};

}

ActionResult runFileChain(const Chain& chain, const ActionRegistry& registry, const ActionContext& context) {
    if (context.files.empty()) return toolFailed("error.convert.input");
    if (const auto problem = chainProblem(chain, registry)) return toolFailed(problem->key, std::to_string(problem->step) + ". " + problem->detail);
    const WorkFolder work(outputFolder(context));
    if (work.path().empty()) return toolFailed("error.convert.output", std::to_string(GetLastError()));
    return Run(chain, registry, context, work.path()).go();
}

void registerUserFileActions(ActionRegistry& registry) {
    const auto steps = std::make_shared<ActionRegistry>();
    registerFileActions(*steps);
    registerUserActions(registry, loadAutomations(), {
        [steps](const Chain& chain, const ActionContext& context, const Json&) { return runFileChain(chain, *steps, context); },
        [](const Command& command, const ActionContext& context, const Json&) {
            auto done = runCommand(command, context);
            if (!done.ok || command.result != CommandResult::Copy || done.text.empty()) return done;
            if (!copyAnswer(done.text)) return toolFailed("automation.error.clipboard");
            done.notices = {{"automation.copied", {}}};
            return done;
        }});
}

}
