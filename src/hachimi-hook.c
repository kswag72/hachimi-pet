/*
 * hachimi-hook.exe - Ultra-fast silent Win32 hook client for Antigravity
 * Compiled with /SUBSYSTEM:WINDOWS (zero console window flash).
 *
 * Reads hook JSON from stdin (if piped/file), extracts top-level event fields,
 * sends compact single-line JSON to 127.0.0.1:47832 with strict 150ms timeout,
 * and ALWAYS writes "{}\n" to stdout and exits 0.
 */

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "ws2_32.lib")

#define MAX_STDIN_BYTES  65536
#define MAX_OUT_BYTES    1024
#define TIMEOUT_MS       150

static void WriteOkAndExit(void) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut != NULL && hOut != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hOut, "{}\n", 3, &written, NULL);
    }
}

static size_t ReadStdinIfAvailable(char *buf, size_t cap) {
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    if (hIn == NULL || hIn == INVALID_HANDLE_VALUE) return 0;

    DWORD ft = GetFileType(hIn);
    if (ft != FILE_TYPE_PIPE && ft != FILE_TYPE_DISK) return 0;

    size_t total = 0;
    while (total + 1 < cap) {
        DWORD got = 0;
        BOOL ok = ReadFile(hIn, buf + total, (DWORD)(cap - 1 - total), &got, NULL);
        if (!ok || got == 0) break;
        total += got;
    }
    buf[total] = '\0';
    return total;
}

static bool ExtractTopLevelJsonString(const char *json, size_t len, const char *key, char *out, size_t out_cap) {
    size_t klen = strlen(key);
    size_t i = 0;
    int depth = 0;
    bool inStr = false;
    bool esc = false;

    while (i < len) {
        char c = json[i];
        if (inStr) {
            if (esc) { esc = false; }
            else if (c == '\\') { esc = true; }
            else if (c == '"') { inStr = false; }
            ++i;
            continue;
        }
        if (c == '{' || c == '[') { depth++; ++i; continue; }
        if (c == '}' || c == ']') { depth--; ++i; continue; }

        if (c == '"' && depth == 1) {
            size_t kstart = ++i;
            while (i < len) {
                char kc = json[i];
                if (esc) { esc = false; }
                else if (kc == '\\') { esc = true; }
                else if (kc == '"') { break; }
                ++i;
            }
            size_t kend = i;
            if (i < len) ++i;
            while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
            if (i < len && json[i] == ':') {
                ++i;
                while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
                if ((kend - kstart == klen) && memcmp(json + kstart, key, klen) == 0 &&
                    i < len && json[i] == '"') {
                    ++i;
                    size_t o = 0;
                    bool ves = false;
                    while (i < len) {
                        char vc = json[i++];
                        if (ves) {
                            ves = false;
                            if (o + 1 < out_cap) {
                                if (vc == 'n') out[o++] = ' ';
                                else if (vc == 'r') out[o++] = ' ';
                                else if (vc == 't') out[o++] = ' ';
                                else out[o++] = vc;
                            }
                        } else if (vc == '\\') {
                            ves = true;
                        } else if (vc == '"') {
                            break;
                        } else {
                            if (o + 1 < out_cap) out[o++] = vc;
                        }
                    }
                    if (out_cap > 0) out[o] = '\0';
                    return true;
                }
            }
            continue;
        }
        if (c == '"') { inStr = true; esc = false; }
        ++i;
    }
    return false;
}

static size_t AppendJsonEscaped(char *dst, size_t cap, size_t pos, const char *s) {
    while (*s && pos + 2 < cap) {
        unsigned char c = (unsigned char)*s++;
        if (c == '"' || c == '\\') {
            if (pos + 2 >= cap) break;
            dst[pos++] = '\\';
            dst[pos++] = (char)c;
        } else if (c < 0x20) {
            dst[pos++] = ' ';
        } else {
            dst[pos++] = (char)c;
        }
    }
    return pos;
}

static void GetEnvUtf8(const char *name, char *out, size_t cap, const char *defval) {
    DWORD n = GetEnvironmentVariableA(name, out, (DWORD)cap);
    if (n == 0 || n >= cap) {
        size_t dl = strlen(defval);
        if (dl >= cap) dl = cap - 1;
        memcpy(out, defval, dl);
        out[dl] = '\0';
    }
}

static void SendHookPayload(const char *host, int port, const char *payload, size_t plen) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        return;
    }

    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }

    int rc = connect(s, (struct sockaddr *)&addr, sizeof(addr));
    bool connected = (rc == 0);
    if (!connected && WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set wfds, efds;
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
        FD_SET(s, &wfds);
        FD_SET(s, &efds);
        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = TIMEOUT_MS * 1000;
        if (select(0, NULL, &wfds, &efds, &tv) > 0 && FD_ISSET(s, &wfds)) {
            int err = 0;
            int elen = sizeof(err);
            if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&err, &elen) == 0 && err == 0) {
                connected = true;
            }
        }
    }

    if (connected) {
        size_t sent = 0;
        while (sent < plen) {
            int n = send(s, payload + sent, (int)(plen - sent), 0);
            if (n > 0) {
                sent += (size_t)n;
                continue;
            }
            if (n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
                fd_set wfds;
                FD_ZERO(&wfds);
                FD_SET(s, &wfds);
                struct timeval tv = { 0, TIMEOUT_MS * 1000 };
                if (select(0, NULL, &wfds, NULL, &tv) <= 0) break;
                continue;
            }
            break;
        }
    }

    closesocket(s);
    WSACleanup();
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nCmdShow) {
    (void)hInstance; (void)hPrevInstance; (void)lpCmdLine; (void)nCmdShow;

    char *inBuf = (char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, MAX_STDIN_BYTES);
    if (inBuf) {
        size_t inLen = ReadStdinIfAvailable(inBuf, MAX_STDIN_BYTES);
        if (inLen > 0) {
            char evt[48]    = {0};
            char cid[128]   = {0};
            char reason[64] = {0};
            char host[64]   = {0};
            char portStr[16]= {0};
            char src[48]    = {0};

            if (!ExtractTopLevelJsonString(inBuf, inLen, "hookEventName", evt, sizeof(evt))) {
                ExtractTopLevelJsonString(inBuf, inLen, "event", evt, sizeof(evt));
            }
            if (!ExtractTopLevelJsonString(inBuf, inLen, "conversationId", cid, sizeof(cid))) {
                ExtractTopLevelJsonString(inBuf, inLen, "cid", cid, sizeof(cid));
            }
            if (!ExtractTopLevelJsonString(inBuf, inLen, "terminationReason", reason, sizeof(reason))) {
                ExtractTopLevelJsonString(inBuf, inLen, "reason", reason, sizeof(reason));
            }

            if (evt[0]) {
                GetEnvUtf8("HACHIMI_HOST", host, sizeof(host), "127.0.0.1");
                GetEnvUtf8("HACHIMI_PORT", portStr, sizeof(portStr), "47832");
                GetEnvUtf8("HACHIMI_SRC", src, sizeof(src), "win");
                int port = atoi(portStr);
                if (port <= 0 || port > 65535) port = 47832;

                char out[MAX_OUT_BYTES];
                size_t p = 0;
                const char *s1 = "{\"event\":\"";
                const char *s2 = "\",\"cid\":\"";
                const char *s3 = "\",\"reason\":\"";
                const char *s4 = "\",\"src\":\"";
                const char *s5 = "\"}\n";

                memcpy(out + p, s1, strlen(s1)); p += strlen(s1);
                p = AppendJsonEscaped(out, MAX_OUT_BYTES - 32, p, evt);
                memcpy(out + p, s2, strlen(s2)); p += strlen(s2);
                p = AppendJsonEscaped(out, MAX_OUT_BYTES - 24, p, cid);
                memcpy(out + p, s3, strlen(s3)); p += strlen(s3);
                p = AppendJsonEscaped(out, MAX_OUT_BYTES - 16, p, reason);
                memcpy(out + p, s4, strlen(s4)); p += strlen(s4);
                p = AppendJsonEscaped(out, MAX_OUT_BYTES - 4, p, src);
                memcpy(out + p, s5, strlen(s5)); p += strlen(s5);

                SendHookPayload(host, port, out, p);
            }
        }
        HeapFree(GetProcessHeap(), 0, inBuf);
    }

    WriteOkAndExit();
    return 0;
}
