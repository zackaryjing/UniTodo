#include "protocol.hpp"

#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;
using namespace todo;

namespace {

void check(bool passes, const char* reason) {
    if (!passes) throw std::runtime_error(reason);
}

void roundtrip(Store& client, ServerStore& server) {
    for (int page = 0; page < 10; ++page) {
        auto upload = client.snapshot();
        auto reply = server.sync(parse_request(Json::parse(request_json(upload).dump())));
        auto decoded = parse_response(Json::parse(response_json(reply).dump()), upload);
        check(client.apply_sync(upload, decoded), "Sync response discarded");
        if (!reply.more && client.status().queued == 0) return;
    }
    throw std::runtime_error("Batch pagination did not finish");
}

void verify(const fs::path& root) {
    Store linux(root / "linux");
    Store phone(root / "phone");
    ServerStore server(root / "server.sqlite3");
    auto a = linux.add({{"跑完模型 [第一次]", false, "GPU", {"research"}}}).at(0);
    auto b = linux.add({{"复习算法", false, "", {}}}, a.id, true).at(0);
    check(linux.list().front().id == b.id, "Insert above");
    linux.move(b.id, a.id);
    check(linux.list().front().id == a.id, "Manual ordering");
    check(linux.undo() && linux.list().front().id == b.id, "Undo ordering");
    auto original = linux.snapshot();
    auto first = server.sync(original);
    auto retry = server.sync(original);
    check(first.cursor == retry.cursor, "Retry created duplicate revisions");
    check(linux.apply_sync(original, retry), "Initial reply rejected");
    roundtrip(phone, server);

    linux.edit({a.id}, {{"title", "重新训练模型"}});
    phone.complete({a.id}, true);
    roundtrip(phone, server);
    roundtrip(linux, server);
    roundtrip(phone, server);
    auto merged = phone.find(a.id).value();
    check(merged.title == "重新训练模型" && merged.completed && merged.note == "GPU", "Field merge lost a change");

    linux.remove({a.id});
    phone.edit({a.id}, {{"title", "过时的修改"}});
    roundtrip(linux, server);
    roundtrip(phone, server);
    check(phone.find(a.id)->deleted_at.has_value(), "Offline edit revived a deleted task");
    check(linux.undo(), "Could not undo deletion");
    roundtrip(linux, server);
    roundtrip(phone, server);
    check(!phone.find(a.id)->deleted_at && phone.find(a.id)->title == "重新训练模型", "Delete undo did not replicate");

    auto stable = linux.snapshot();
    auto reply = server.sync(stable);
    linux.edit({a.id}, {{"note", "saved during sync"}});
    check(linux.apply_sync(stable, reply), "Local edit blocked acknowledgement");
    check(linux.find(a.id)->note == "saved during sync" && linux.status().queued == 1, "Edit during sync was lost");
    auto old = linux.snapshot();
    roundtrip(linux, server);
    check(!linux.apply_sync(old, reply), "Stale cursor accepted");

    auto drafts = parse_markdown("- [ ] 测试 \\[原文\\]\n  * [X] 完成\nignored\n");
    check(drafts.size() == 2 && drafts[0].title == "测试 [原文]" && drafts[1].completed, "Markdown import");
    auto imported = linux.add(drafts);
    check(markdown(imported) == "- [ ] 测试 \\[原文\\]\n- [x] 完成\n", "Markdown output");
    check(linux.list({Filter::all, Sort::manual, "GPU", ""}).empty(), "Search should reflect the new note");
    check(linux.list({Filter::all, Sort::manual, "", "research"}).size() == 1, "Tag filter");
    linux.backup(root / "backup.sqlite3");
    check(fs::file_size(root / "backup.sqlite3") > 0, "SQLite backup");
    try {
        linux.backup(root / "backup.sqlite3");
        check(false, "Backup overwrote a file");
    } catch (const InputError&) {}

    std::vector<Draft> page;
    for (int index = 0; index < 225; ++index) page.push_back({"Batch " + std::to_string(index), false, "", {}});
    linux.add(page);
    roundtrip(linux, server);
    roundtrip(phone, server);
    auto all = phone.list({Filter::all, Sort::manual, {}, {}});
    check(all.size() == 229 && phone.status().cursor == linux.status().cursor, "Batch pull did not converge");
    ServerStore different(root / "different.sqlite3");
    try {
        different.sync(linux.snapshot());
        check(false, "Wrong server accepted");
    } catch (const SyncConflict&) {}
}

}

int main() {
    auto root = fs::temp_directory_path() / ("unitodo-test-" + uuid());
    fs::create_directory(root);
    try {
        verify(root);
        fs::remove_all(root);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        fs::remove_all(root);
        return 1;
    }
}
