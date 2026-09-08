#import <AppKit/AppKit.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAK4_MENU_RUNTIME "cache-fixture"
#define MAK4_MENU_ENTRY "cache_fixture"
#define MAK4_MENU_STATE "cache-fixture"
#define MAK4_MENU_STYLE "/config/panel.json"
#define MAK4_MENU_STYLE_FILE "bar.json"
#define main cache_controller_main
#include "../src/menubar/title-controller.mm"
#undef main

extern char **environ;

static void
check(bool condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "%s\n", message);
        exit(1);
    }
}

static void
put(const fs::path &path, const char *text)
{
    fs::create_directories(path.parent_path());
    FILE *file = fopen(path.c_str(), "wb");
    check(file && fputs(text, file) >= 0, "fixture write failed");
    check(!fclose(file), "fixture close failed");
}

static void
complete(const fs::path &cached)
{
    const char *names[] = {"pieces.tsv", "piece.png", "solid/pieces.tsv",
        "solid/piece.png", "menu/pieces.tsv", "menu/piece.png"};
    for (auto name : names) {
        NSData *data = [NSData dataWithContentsOfFile:@((cached/name).c_str())];
        check([data isEqualToData:[@"pixels" dataUsingEncoding:NSUTF8StringEncoding]],
            "cached artwork is incomplete or corrupt");
    }
}

int
main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "--publish")) {
        char token;
        check(read(STDIN_FILENO, &token, 1) == 1, "publisher barrier failed");
        @autoreleasepool {
            try {
                style=argv[3];
                copyStyle(argv[2],fs::path(argv[2])/"runtime.dylib");
            } catch (const std::exception &error) {
                fprintf(stderr,"%s\n",error.what());
                return 1;
            }
        }
        return 0;
    }
    @autoreleasepool {
        try {
            char pattern[]="/private/tmp/mak4-style.XXXXXX";
            char *created=mkdtemp(pattern);
            check(created,"fixture directory failed");
            fs::path root=created;
            fs::path assets=root/"assets/panel";
            fs::path state=root/"state";
            fs::create_directories(state);
            for (auto name : {"pieces.tsv","piece.png","solid/pieces.tsv",
                "solid/piece.png","menu/pieces.tsv","menu/piece.png"})
                put(assets/name,"pixels");
            put(root/"config/panel.json","{}");
            check(setenv("MAK4_MENU_CONFIG",(root/"config/panel.json").c_str(),1)==0,
                "fixture config failed");
            style=state;
            copyStyle(root,root/"runtime.dylib");
            NSData *json=[NSData dataWithContentsOfFile:@((state/"bar.json").c_str())];
            NSDictionary *config=[NSJSONSerialization JSONObjectWithData:json options:0 error:nil];
            check([config[@"panelAssets"] isKindOfClass:NSString.class],"cached asset path missing");
            fs::path cached=[config[@"panelAssets"] UTF8String];
            complete(cached);

            fs::remove(cached/"pieces.tsv");
            fs::remove_all(cached/"solid");
            put(cached/"orphan.png","old");
            copyStyle(root,root/"runtime.dylib");
            complete(cached);
            check(!fs::exists(cached/"orphan.png"),"incomplete cache was retained");
            put(cached/"piece.png","broken");
            copyStyle(root,root/"runtime.dylib");
            complete(cached);

            fs::remove(cached/"pieces.tsv");
            int gate[2];
            check(pipe(gate)==0,"publisher pipe failed");
            check(fcntl(gate[0],F_SETFD,FD_CLOEXEC)==0 &&
                fcntl(gate[1],F_SETFD,FD_CLOEXEC)==0,"publisher pipe flags failed");
            posix_spawn_file_actions_t actions;
            check(posix_spawn_file_actions_init(&actions)==0,"publisher actions failed");
            check(posix_spawn_file_actions_adddup2(&actions,gate[0],STDIN_FILENO)==0,
                "publisher input failed");
            pid_t children[8];
            char *resolved=realpath(argv[0],nullptr);
            check(resolved,"fixture executable missing");
            char *args[]={resolved,(char *)"--publish",(char *)root.c_str(),
                (char *)state.c_str(),nullptr};
            for (auto &child : children)
                check(posix_spawn(&child,args[0],&actions,nullptr,args,environ)==0,
                    "publisher spawn failed");
            check(posix_spawn_file_actions_destroy(&actions)==0,"publisher actions cleanup failed");
            close(gate[0]);
            check(write(gate[1],"xxxxxxxx",8)==8,"publisher release failed");
            close(gate[1]);
            for (auto child : children) {
                int status;
                check(waitpid(child,&status,0)==child && WIFEXITED(status) &&
                    WEXITSTATUS(status)==0,"concurrent artwork publication failed");
            }
            free(resolved);
            complete(cached);
            for (const auto &entry : fs::directory_iterator(state))
                check(entry.path()==cached || entry.path().filename()=="bar.json" ||
                    entry.path().string().rfind(cached.string()+".retired.",0)==0,
                    "unpublished artwork directory retained");
            fs::remove_all(root);
            puts("PASS: real cache builder repairs incomplete artwork and concurrent owners");
        } catch (const std::exception &error) {
            fprintf(stderr,"%s\n",error.what());
            return 1;
        }
    }
    return 0;
}
