#pragma once
#include "watch.h"

namespace preview {
class FolderWatch {
    mak4_folder_watch watch{};
public:
    FolderWatch() = default;
    FolderWatch(const FolderWatch &) = delete;
    FolderWatch &operator=(const FolderWatch &) = delete;
    ~FolderWatch() { stop(); }
    bool active() const { return mak4_folder_watch_active(&watch) != 0; }
    bool start(CFStringRef path, FSEventStreamCallback callback) {
        return mak4_folder_watch_start(&watch, path, callback) != 0;
    }
    void stop(dispatch_group_t drain = nullptr) {
        mak4_folder_watch_stop(&watch, drain);
    }
};
}
