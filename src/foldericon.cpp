#include "fit.hpp"
// Folder, volume, and other place icons. The engine is in fit.hpp.
int main(int argc, char **argv) {
  int status = 0;
  int failed = runCli("foldericon", [&] {
    std::string command = argc > 1 ? argv[1] : "";
    if (command == "prepare" && argc >= 4 && argc <= 6)
      prepareFit({argc >= 5 ? argv[4] : "match", fs::absolute(argv[2]).string(),
                  argc == 6 ? argv[5] : "folder"},
                 fs::absolute(argv[3]));
    else if (command == "forget" && argc >= 4)
      forgetNames(fs::absolute(argv[2]), std::set<std::string>(argv + 3, argv + argc));
    else if (command == "update" && argc == 3)
      status = updateFit(fs::absolute(argv[2])) ? 0 : 3; // 3: nothing new to apply
    else if (command == "update-cached" && argc >= 3) { // new|same<TAB>DIR per backup
      auto index = cacheIndex();
      for (int i = 2; i < argc; i++)
        std::cout << (updateFit(fs::absolute(argv[i]), false, &index) ? "new" : "same") << '\t'
                  << argv[i] << '\n';
    } else if (command == "expand" && argc >= 3) {
      // As the backup's owner: tagged plain replacements, so apply clones them.
      std::vector<size_t> counts(argc - 2);
      eachParallel(argc - 2, [&](int i) { counts[i] = expand(fs::absolute(argv[i + 2])); });
    } else if ((command == "apply" || command == "restore") && argc >= 3) {
      std::vector<size_t> counts(argc - 2);
      eachParallel(argc - 2, [&](int i) { counts[i] = change(fs::absolute(argv[i + 2]), command == "restore"); });
      for (auto n : counts)
        reportChange(n, command == "restore");
    } else if ((command == "verify" || command == "verify-restored") && argc >= 3) {
      std::vector<size_t> counts(argc - 2);
      eachParallel(argc - 2, [&](int i) { counts[i] = verify(fs::absolute(argv[i + 2]), command == "verify-restored"); });
      for (auto n : counts)
        reportVerify(n);
    } else if (command == "status" && argc >= 3) { // STATE<TAB>DIR per backup, DIR as given
      auto index = cacheIndex();
      std::vector<std::set<std::string>> live(argc - 2);
      std::map<std::string, std::string> digests;
      for (int i = 2; i < argc; i++) {
        try {
          std::string target;
          auto dir = fs::path(argv[i]);
          if (fs::exists(dir / "fit.txt")) {
            target = readFit(dir).target;
          } else if (fs::exists(dir / "app.txt")) {
            std::ifstream f(dir / "app.txt");
            std::string line;
            if (std::getline(f, line) && !line.empty())
              target = "app:" + line;
          }
          if (!target.empty()) {
            auto it = digests.find(target);
            if (it == digests.end())
              it = digests.emplace(target, targetDigest(target)).first;
            if (!it->second.empty()) {
              auto hit = index.find(it->second);
              if (hit != index.end())
                live[i - 2] = hit->second;
            }
          }
        } catch (const std::exception &) {
        }
      }
      std::vector<const char *> states(argc - 2);
      eachParallel(argc - 2, [&](int i) { states[i] = applyState(argv[i + 2], &live[i]); });
      for (int i = 2; i < argc; i++)
        std::cout << states[i - 2] << '\t' << argv[i] << '\n';
    } else if ((command == "verify-size" || command == "check-size") && argc == 3)
      verifyFitSize(fs::absolute(argv[2]), command == "check-size");
    else if (command == "render" && argc >= 3 && argc <= 5) {
      id icon = targetIcon(argc == 5 ? argv[4] : "folder");
      renderIcon(icon, fs::absolute(argv[2]), argc >= 4 ? std::stoi(argv[3]) : 256);
      msg<void>(icon, "release");
      std::cout << "Rendered actual IconServices icon: " << fs::absolute(argv[2]) << "\n";
    } else if (command == "inspect" && argc <= 3)
      inspectTarget(argc == 3 ? argv[2] : "folder");
    else
      throw std::runtime_error(
          "Usage: foldericon-core prepare IMAGE|DIR BACKUP_DIR [match|canvas] [TARGET] | update "
          "BACKUP_DIR | update-cached BACKUP_DIR... | forget BACKUP_DIR NAME... | expand BACKUP_DIR... | apply BACKUP_DIR... | restore BACKUP_DIR... | verify BACKUP_DIR... | "
          "verify-restored BACKUP_DIR... | status BACKUP_DIR... | verify-size BACKUP_DIR | check-size BACKUP_DIR | "
          "render OUTPUT.png [SIZE] [TARGET] | inspect [TARGET]\n"
          "TARGET: folder (default) | type:UTI | app:PATH | PATH");
  });
  return failed ? failed : status;
}
