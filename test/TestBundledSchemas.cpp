#include <windows.h>
#include <rime_api.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
  if (argc != 3) return 2;
  const auto shared = std::filesystem::absolute(argv[1]).u8string();
  const auto user = std::filesystem::absolute(argv[2]).u8string();
  std::filesystem::create_directories(user);
  const auto logs = (std::filesystem::path(user) / "logs").u8string();
  std::filesystem::create_directories(logs);
  RIME_STRUCT(RimeTraits, traits);
  traits.shared_data_dir = shared.c_str();
  traits.user_data_dir = user.c_str();
  traits.app_name = "rime.endfield.bundle.test";
  traits.log_dir = logs.c_str();
  traits.min_log_level = 1;
  auto* api = rime_get_api();
  api->setup(&traits);
  api->initialize(&traits);
  if (api->start_maintenance(true)) api->join_maintenance_thread();
  RimeSchemaList schemas{};
  if (!api->get_schema_list(&schemas) || !schemas.size) {
    std::cerr << "No schemas deployed\n"; return 3;
  }
  std::vector<std::string> ids;
  for (size_t i = 0; i < schemas.size; ++i) {
    ids.emplace_back(schemas.list[i].schema_id);
    std::cout << "SCHEMA " << ids.back() << " " << schemas.list[i].name << "\n";
  }
  api->free_schema_list(&schemas);
  const auto session = api->create_session();
  if (!session) return 4;
  int failed = 0;
  for (const auto& id : ids) {
    api->clear_composition(session);
    if (!api->select_schema(session, id.c_str())) { ++failed; continue; }
    api->set_option(session, "ascii_mode", false);
    const std::string code = id.find("wubi") != std::string::npos ? "wq" : "ni";
    for (char key : code) api->process_key(session, key, 0);
    RIME_STRUCT(RimeContext, context);
    const bool got = api->get_context(session, &context);
    bool found = false;
    if (got) {
      for (int i = 0; i < context.menu.num_candidates; ++i) {
        const auto& candidate = context.menu.candidates[i];
        if (candidate.text && std::string(candidate.text) == "你") found = true;
      }
      std::cout << "INPUT " << id << " code=" << code << " candidates=" << context.menu.num_candidates
                << " contains-ni=" << found << "\n";
      api->free_context(&context);
    }
    if (!found) ++failed;
    api->process_key(session, ' ', 0);
    RIME_STRUCT(RimeCommit, commit);
    if (api->get_commit(session, &commit)) {
      std::cout << "COMMIT " << id << " " << commit.text << "\n";
      api->free_commit(&commit);
    } else { ++failed; }
    api->clear_composition(session);
    api->process_key(session, 0xffc1, 0); // F4
    RIME_STRUCT(RimeContext, menu);
    if (!api->get_context(session, &menu) || menu.menu.num_candidates == 0) {
      std::cerr << "F4 menu missing: " << id << "\n"; ++failed;
    } else {
      std::cout << "F4 " << id << " items=" << menu.menu.num_candidates << "\n";
      api->free_context(&menu);
    }
    api->process_key(session, 0xff1b, 0);
  }
  // Paged scan: a rare character ranks far below the seven common ones, so the
  // probe walks the whole menu instead of only the first page.
  const auto menu_contains = [&](const char* expected, int max_pages) {
    for (int page = 0; page <= max_pages; ++page) {
      if (page > 0) api->process_key(session, 0xff56, 0);  // Page_Down
      RIME_STRUCT(RimeContext, context);
      if (!api->get_context(session, &context)) return false;
      bool found = false;
      for (int i = 0; i < context.menu.num_candidates; ++i) {
        const auto& candidate = context.menu.candidates[i];
        if (candidate.text && std::string(candidate.text) == expected) {
          found = true;
          break;
        }
      }
      const bool last = context.menu.is_last_page;
      api->free_context(&context);
      if (found) return true;
      if (last) return false;
    }
    return false;
  };

  const auto big_table_probe = [&](const char* id, const char* code,
                                   const char* expected) {
    api->clear_composition(session);
    if (!api->select_schema(session, id)) { ++failed; return; }
    api->set_option(session, "ascii_mode", false);
    for (const char* key = code; *key; ++key) api->process_key(session, *key, 0);
    const bool found = menu_contains(expected, 400);
    std::cout << "BIGTABLE " << id << " code=" << code << " text=" << expected
              << " present=" << found << "\n";
    if (!found) ++failed;
  };

  const auto rare_probe = [&](const char* id, const char* code, const char* expected) {
    api->clear_composition(session);
    if (!api->select_schema(session, id)) { ++failed; return; }
    api->set_option(session, "ascii_mode", false);
    for (const char* key = code; *key; ++key) api->process_key(session, *key, 0);
    RIME_STRUCT(RimeContext, context);
    bool found = false;
    if (api->get_context(session, &context)) {
      for (int i = 0; i < context.menu.num_candidates; ++i) {
        const auto& candidate = context.menu.candidates[i];
        if (candidate.text && std::string(candidate.text) == expected) {
          found = !candidate.comment || candidate.comment[0] == '\0';
        }
      }
      api->free_context(&context);
    }
    std::cout << "RARE " << id << " code=" << code << " text=" << expected
              << " present-with-empty-comment=" << found << "\n";
    if (!found) ++failed;
  };
  rare_probe("rime_ice", "cei", "𤭢");
  rare_probe("wubi86_jidian", "aej", "﨟");
  // The bundled 41448 big table must stay imported after 8105. This character
  // is absent from 8105, so it is only reachable while the big table is
  // enabled; a commented-out import would silently drop it again.
  big_table_probe("rime_ice", "cun", "拵");
  if (ids.size() != 9) ++failed;
  if (!RimeFindModule("lua")) { std::cerr << "Lua plugin missing\n"; ++failed; }
  api->clear_composition(session);
  if (api->select_schema(session, "rime_ice")) {
    api->set_option(session, "emoji", true);
    for (const char* key = "kaixin"; *key; ++key) api->process_key(session, *key, 0);
    RIME_STRUCT(RimeContext, emoji_context);
    bool emoji_found = false;
    if (api->get_context(session, &emoji_context)) {
      for (int i = 0; i < emoji_context.menu.num_candidates; ++i) {
        const auto& candidate = emoji_context.menu.candidates[i];
        if (candidate.text && std::string(candidate.text) == "😄") emoji_found = true;
      }
      api->free_context(&emoji_context);
    }
    std::cout << "EMOJI kaixin present=" << emoji_found << "\n";
    if (!emoji_found) ++failed;
  } else { ++failed; }
  api->destroy_session(session);
  api->finalize();
  std::cout << "RESULT schemas=" << ids.size() << " failures=" << failed << "\n";
  return failed ? 1 : 0;
}
