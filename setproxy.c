// set_proxy.c
// cl set_proxy.c /Fe:setproxy.exe
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <winreg.h>
#include <stdio.h>
#include <string.h>
#include <conio.h>
#include <stdlib.h>
#include <stdbool.h>

static void trim_newline(char *s) {
    s[strcspn(s, "\r\n")] = 0;
}

// read password masked with '*'
static void get_password(char *buffer, size_t size) {
    int ch; size_t i = 0;
    for (;;) {
        ch = _getch();
        if (ch == '\r' || ch == '\n') { putchar('\n'); break; }
        if (ch == '\b') {
            if (i > 0) { i--; fputs("\b \b", stdout); }
            continue;
        }
        if (i + 1 < size) { buffer[i++] = (char)ch; putchar('*'); }
    }
    buffer[i] = '\0';
}

// percent-encode username/password so special characters don't break the URL
static bool is_unreserved(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ||
           (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') ||
           c == '-' || c == '.' || c == '_' || c == '~';
}

static void pct_encode(const char *in, char *out, size_t outsz) {
    static const char *hex = "0123456789ABCDEF";
    size_t oi = 0;
    for (size_t i = 0; in[i] != '\0'; ++i) {
        unsigned char c = (unsigned char)in[i];
        if (is_unreserved(c)) {
            if (oi + 1 >= outsz) break;
            out[oi++] = (char)c;
        } else {
            if (oi + 3 >= outsz) break;
            out[oi++] = '%';
            out[oi++] = hex[c >> 4];
            out[oi++] = hex[c & 0x0F];
        }
    }
    if (oi < outsz) out[oi] = '\0'; else out[outsz - 1] = '\0';
}

static LONG set_reg_env_var(HKEY root, const char *name, const char *value) {
    HKEY hKey;
    LONG r = RegCreateKeyExA(root, "Environment", 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL);
    if (r != ERROR_SUCCESS) return r;
    if (value) {
        r = RegSetValueExA(hKey, name, 0, REG_EXPAND_SZ, (const BYTE*)value, (DWORD)(strlen(value) + 1));
    } else {
        r = RegDeleteValueA(hKey, name);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(hKey);
    return r;
}

static void broadcast_env_change(void) {
    DWORD_PTR res = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        (LPARAM)L"Environment",
                        SMTO_ABORTIFHUNG, 5000, &res);
}

static void set_process_env(const char *name, const char *value) {
    SetEnvironmentVariableA(name, value);
}

int main(int argc, char *argv[]) {
    const char *no_proxy_val = "localhost,127.0.0.1";

    // Handle --clear
    if (argc > 1 && strcmp(argv[1], "--clear") == 0) {
        const char *vars[] = {"HTTP_PROXY","HTTPS_PROXY","NO_PROXY",
                              "http_proxy","https_proxy","no_proxy"};
        for (int i = 0; i < 6; i++) {
            set_process_env(vars[i], NULL);
            set_reg_env_var(HKEY_CURRENT_USER, vars[i], NULL);
        }
        broadcast_env_change();
        printf("Cleared HTTP_PROXY, HTTPS_PROXY, and NO_PROXY.\n");
        return 0;
    }

    char host[256], user[128], pass[128];
    char user_enc[384], pass_enc[384];
    char proxy[1024];

    printf("Enter proxy host:port (e.g., 127.0.0.1:8080): ");
    if (!fgets(host, sizeof(host), stdin)) return 1;
    trim_newline(host);
    if (host[0] == '\0') {
        fprintf(stderr, "Host:port is required.\n");
        return 1;
    }

    printf("Enter username (leave blank for none): ");
    if (!fgets(user, sizeof(user), stdin)) return 1;
    trim_newline(user);

    if (user[0] != '\0') {
        printf("Enter password (leave blank for none): ");
        get_password(pass, sizeof(pass));
    } else {
        pass[0] = '\0';
    }

    if (user[0] != '\0') {
        pct_encode(user, user_enc, sizeof(user_enc));
        pct_encode(pass, pass_enc, sizeof(pass_enc));
        if (pass[0] != '\0')
            snprintf(proxy, sizeof(proxy), "http://%s:%s@%s", user_enc, pass_enc, host);
        else
            snprintf(proxy, sizeof(proxy), "http://%s@%s", user_enc, host);
    } else {
        snprintf(proxy, sizeof(proxy), "http://%s", host);
    }

    // Set for current process
    set_process_env("HTTP_PROXY",  proxy);
    set_process_env("HTTPS_PROXY", proxy);
    set_process_env("http_proxy",  proxy);
    set_process_env("https_proxy", proxy);
    set_process_env("NO_PROXY",    no_proxy_val);
    set_process_env("no_proxy",    no_proxy_val);

    // Persist for current user
    LONG r1 = set_reg_env_var(HKEY_CURRENT_USER, "HTTP_PROXY",  proxy);
    LONG r2 = set_reg_env_var(HKEY_CURRENT_USER, "HTTPS_PROXY", proxy);
    LONG r3 = set_reg_env_var(HKEY_CURRENT_USER, "NO_PROXY",    no_proxy_val);

    if (r1 != ERROR_SUCCESS || r2 != ERROR_SUCCESS || r3 != ERROR_SUCCESS) {
        fprintf(stderr, "Warning: failed to persist to registry (codes %ld, %ld, %ld).\n", r1, r2, r3);
    } else {
        broadcast_env_change();
    }

    printf("Set HTTP_PROXY and HTTPS_PROXY to: %s\n", proxy);
    printf("Set NO_PROXY to: %s\n", no_proxy_val);
    printf("New terminals and apps will pick these up automatically.\n");

    if (user[0] != '\0') {
        printf("Note: credentials are stored in plaintext in your user environment.\n");
    }
    return 0;
}
