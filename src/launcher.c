#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void extract_target_name(const char *exe_path, char *out_name, const size_t out_size) {
    if (!out_name || out_size == 0) return;
    const char *base = exe_path;
    for (const char *p = exe_path; *p; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    size_t len = strlen(base);
    if (len >= out_size) len = out_size - 1;
    memcpy(out_name, base, len);
    out_name[len] = '\0';
    if (len > 4 && strcmp(out_name + len - 4, ".exe") == 0) {
        out_name[len - 4] = '\0';
        len -= 4;
    }
    const char *suffix = "_Launcher";
    const size_t suffix_len = strlen(suffix);
    if (len > suffix_len && strcmp(out_name + len - suffix_len, suffix) == 0) {
        out_name[len - suffix_len] = '\0';
    }
}

static void read_launcher_override(const char *root_dir, const char *stub_name,
                                   char *target_name, const size_t target_size,
                                   char *extra_args, const size_t args_size) {
    extra_args[0] = '\0';
    char cfg_path[4608];
    FILE *f = NULL;

    int n = snprintf(cfg_path, sizeof(cfg_path), "%s/%s.ini", root_dir, stub_name);
    if (n > 0 && (size_t)n < sizeof(cfg_path)) {
        f = fopen(cfg_path, "r");
    }
    if (!f) {
        n = snprintf(cfg_path, sizeof(cfg_path), "%s/launcher.ini", root_dir);
        if (n > 0 && (size_t)n < sizeof(cfg_path)) {
            f = fopen(cfg_path, "r");
        }
    }
    if (!f) return;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';' || *p == '\n' || *p == '\r' || *p == '\0') continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k_end = eq;
        while (k_end > p && (k_end[-1] == ' ' || k_end[-1] == '\t')) *(--k_end) = '\0';
        char *val = eq + 1;
        while (*val == ' ' || *val == '\t') val++;
        char *v_end = val + strlen(val);
        while (v_end > val && (v_end[-1] == ' ' || v_end[-1] == '\t' || v_end[-1] == '\r' || v_end[-1] == '\n')) {
            *--v_end = '\0';
        }
        if (strcmp(p, "target") == 0 && val[0] != '\0') {
            snprintf(target_name, target_size, "%s", val);
        } else if (strcmp(p, "args") == 0 && val[0] != '\0') {
            snprintf(extra_args, args_size, "%s", val);
        }
    }
    fclose(f);
}

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>

int main(void) {
    char root_dir[MAX_PATH];
    const DWORD len = GetModuleFileNameA(NULL, root_dir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return 1;
    }

    char stub_name[256];
    char target_name[256];
    char extra_args[512];
    extract_target_name(root_dir, stub_name, sizeof(stub_name));
    snprintf(target_name, sizeof(target_name), "%s", stub_name);

    char *last_sep = strrchr(root_dir, '\\');
    if (!last_sep) last_sep = strrchr(root_dir, '/');
    if (last_sep) *last_sep = '\0';

    read_launcher_override(root_dir, stub_name,
                           target_name, sizeof(target_name),
                           extra_args, sizeof(extra_args));

    char target_exe[MAX_PATH + sizeof(target_name) + 16];
    const int n = snprintf(target_exe, sizeof(target_exe), "%s\\bin\\%s.exe", root_dir, target_name);
    if (n < 0 || (size_t)n >= sizeof(target_exe)) {
        return 1;
    }

    const char *raw_cmd = GetCommandLineA();
    const char *user_args = raw_cmd;
    if (*user_args == '"') {
        user_args++;
        while (*user_args && *user_args != '"') user_args++;
        if (*user_args == '"') user_args++;
    } else {
        while (*user_args && *user_args != ' ' && *user_args != '\t') user_args++;
    }
    while (*user_args == ' ' || *user_args == '\t') user_args++;

    const size_t cmd_len = strlen(target_exe) + strlen(extra_args) + strlen(user_args) + 8;
    char *cmd_line = (char *)malloc(cmd_len);
    if (!cmd_line) return 1;

    if (extra_args[0] != '\0' && user_args[0] != '\0') {
        snprintf(cmd_line, cmd_len, "\"%s\" %s %s", target_exe, extra_args, user_args);
    } else if (extra_args[0] != '\0') {
        snprintf(cmd_line, cmd_len, "\"%s\" %s", target_exe, extra_args);
    } else if (user_args[0] != '\0') {
        snprintf(cmd_line, cmd_len, "\"%s\" %s", target_exe, user_args);
    } else {
        snprintf(cmd_line, cmd_len, "\"%s\"", target_exe);
    }

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessA(target_exe, cmd_line, NULL, NULL, FALSE, 0, NULL, root_dir, &si, &pi)) {
        char err_msg[sizeof(target_exe) + 32];
        char err_title[300];
        snprintf(err_msg, sizeof(err_msg), "Failed to launch:\n%s", target_exe);
        snprintf(err_title, sizeof(err_title), "%s Launcher", stub_name);
        MessageBoxA(NULL, err_msg, err_title, MB_OK | MB_ICONERROR);
        free(cmd_line);
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    free(cmd_line);
    return (int)exit_code;
}

#else
    #include <limits.h>
    #include <unistd.h>

static int split_extra_args(char *buf, char **out_tokens, const int max_tokens) {
    int count = 0;
    char *p = buf;
    while (*p != '\0' && count < max_tokens) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        if (*p == '"') {
            p++;
            out_tokens[count++] = p;
            while (*p != '\0' && *p != '"') p++;
            if (*p == '"') *p++ = '\0';
        } else {
            out_tokens[count++] = p;
            while (*p != '\0' && *p != ' ' && *p != '\t') p++;
            if (*p != '\0') *p++ = '\0';
        }
    }
    return count;
}

int main(const int argc, char *argv[]) {
    char root_dir[PATH_MAX];
    const ssize_t len = readlink("/proc/self/exe", root_dir, sizeof(root_dir) - 1);
    if (len <= 0) {
        perror("readlink failed");
        return 1;
    }
    root_dir[len] = '\0';

    char stub_name[256];
    char target_name[256];
    char extra_args[512];
    extract_target_name(root_dir, stub_name, sizeof(stub_name));
    snprintf(target_name, sizeof(target_name), "%s", stub_name);

    char *last_sep = strrchr(root_dir, '/');
    if (last_sep) *last_sep = '\0';
    if (chdir(root_dir) != 0) {
        perror("chdir failed");
        return 1;
    }

    read_launcher_override(root_dir, stub_name,
                           target_name, sizeof(target_name),
                           extra_args, sizeof(extra_args));

    char target_exe[PATH_MAX + sizeof(target_name) + 16];
    const int n = snprintf(target_exe, sizeof(target_exe), "%s/bin/%s", root_dir, target_name);
    if (n < 0 || (size_t)n >= sizeof(target_exe)) {
        return 1;
    }

    if (extra_args[0] == '\0') {
        argv[0] = target_exe;
        execv(target_exe, argv);
        perror(target_exe);
        return 1;
    }

    char *extra_tokens[64];
    const int extra_count = split_extra_args(extra_args, extra_tokens, 64);
    const int total = 1 + extra_count + (argc > 1 ? argc - 1 : 0);
    char **new_argv = malloc((size_t)(total + 1) * sizeof(char *));
    if (!new_argv) return 1;

    int k = 0;
    new_argv[k++] = target_exe;
    for (int i = 0; i < extra_count; ++i) new_argv[k++] = extra_tokens[i];
    for (int i = 1; i < argc; ++i) new_argv[k++] = argv[i];
    new_argv[k] = NULL;

    execv(target_exe, new_argv);
    perror(target_exe);
    free(new_argv);
    return 1;
}
#endif