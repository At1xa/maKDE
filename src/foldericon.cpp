#include "fit.hpp"
#include <atomic>
#include <thread>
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
    else if (command == "update-cached" && argc == 3)
      status = updateFit(fs::absolute(argv[2]), false) ? 0 : 3;
    else if ((command == "apply" || command == "restore") && argc >= 3)
      for (int i = 2; i < argc; i++)
        change(fs::absolute(argv[i]), command == "restore");
    else if ((command == "verify" || command == "verify-restored") && argc >= 3)
      for (int i = 2; i < argc; i++)
        verify(fs::absolute(argv[i]), command == "verify-restored");
    else if (command == "status" && argc >= 3) { // STATE<TAB>DIR per backup, DIR as given
      // Hundreds of MB of bitmaps to hash: one backup per core at a time.
      std::vector<const char *> states(argc - 2);
      std::atomic<int> next{0};
      std::vector<std::thread> pool;
      for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency()); t++)
        pool.emplace_back([&] {
          for (int i; (i = next++) < argc - 2;)
            states[i] = applyState(argv[i + 2]);
        });
      for (auto &t : pool)
        t.join();
      for (int i = 2; i < argc; i++)
        std::cout << states[i - 2] << '\t' << argv[i] << '\n';
    }    else if ((command == "verify-size" || command == "check-size") && argc == 3)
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
          "BACKUP_DIR | update-cached BACKUP_DIR | forget BACKUP_DIR NAME... | apply BACKUP_DIR... | restore BACKUP_DIR... | verify BACKUP_DIR... | "
          "verify-restored BACKUP_DIR... | status BACKUP_DIR... | verify-size BACKUP_DIR | check-size BACKUP_DIR | "
          "render OUTPUT.png [SIZE] [TARGET] | inspect [TARGET]\n"
          "TARGET: folder (default) | type:UTI | app:PATH | PATH");
  });
  return failed ? failed : status;
}
