/* HTTP Server API v2 回歸測試。只送合成資料到本機的臨時連接埠。 */
#define _WIN32_WINNT 0x0601
#include <winsock2.h>
#include <windows.h>
#include <http.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s (last error %lu)\n", __LINE__, #x, GetLastError()); exit(1); } } while (0)
#define OK(x) do { ULONG result = (x); if (result) { printf("FAIL line %d: %s returned %lu\n", __LINE__, #x, result); exit(1); } } while (0)
static const HTTPAPI_VERSION version = HTTPAPI_VERSION_2;
static volatile LONG completions;
static HANDLE done;
static OVERLAPPED async_read;
static ULONG read_result;

static void CALLBACK on_io(PTP_CALLBACK_INSTANCE instance, void *context, void *overlapped,
        ULONG result, ULONG_PTR size, PTP_IO io)
{
    (void)instance; (void)context; (void)size; (void)io;
    CHECK(overlapped == &async_read);
    InterlockedIncrement(&completions);
    read_result = result;
    SetEvent(done);
}

struct receiver
{
    HANDLE queue, started;
    ULONG code;
    HTTP_REQUEST request;
};

static DWORD WINAPI receive(void *arg)
{
    struct receiver *r = arg;
    ULONG bytes;
    SetEvent(r->started);
    r->code = HttpReceiveHttpRequest(r->queue, 0, 0, &r->request, sizeof(r->request), &bytes, NULL);
    return 0;
}

static HANDLE start_receive(struct receiver *r, HANDLE q)
{
    HANDLE thread;
    r->queue = q;
    r->started = CreateEventW(NULL, TRUE, FALSE, NULL);
    CHECK(r->started);
    thread = CreateThread(NULL, 0, receive, r, 0, NULL);
    CHECK(thread && WaitForSingleObject(r->started, 3000) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(thread, 30) == WAIT_TIMEOUT);
    CloseHandle(r->started);
    return thread;
}

static void finish(HANDLE thread, struct receiver *r, ULONG code)
{
    CHECK(WaitForSingleObject(thread, 3000) == WAIT_OBJECT_0);
    if (r->code != code) printf("receive returned %lu, expected %lu\n", r->code, code);
    CHECK(r->code == code);
    CloseHandle(thread);
}

static void run(int round)
{
    struct sockaddr_in addr = {0};
    int len = sizeof(addr), n;
    SOCKET fd;
    HANDLE q, other, thread, pending, unrelated;
    HTTP_SERVER_SESSION_ID session;
    HTTP_URL_GROUP_ID group;
    HTTP_BINDING_INFO binding = {0};
    HTTP_TIMEOUT_LIMIT_INFO timeouts = {0};
    struct receiver r = {0}, wait = {0}, second = {0};
    union { HTTP_REQUEST request; char data[8192]; } buffer;
    HTTP_RESPONSE response = {0};
    HTTP_DATA_CHUNK data = {0};
    char msg[512], reply[1024];
    WCHAR url[96];
    PTP_IO io;
    DWORD ms = 3000, bytes;
    ULONG status;
    const char *host = round % 2 ? "localhost" : "127.0.0.1";
    fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CHECK(fd != INVALID_SOCKET);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(!bind(fd, (struct sockaddr *)&addr, len));
    CHECK(!getsockname(fd, (struct sockaddr *)&addr, &len));
    closesocket(fd);
    swprintf(url, 96, L"http://%hs:%u/", host, ntohs(addr.sin_port));
    OK(HttpCreateServerSession(version, &session, 0));
    OK(HttpCreateRequestQueue(version, NULL, NULL, 0, &q));
    io = CreateThreadpoolIo(q, on_io, NULL, NULL);
    CHECK(io);
    thread = start_receive(&r, q);
    OK(HttpCreateUrlGroup(session, &group, 0));
    OK(HttpAddUrlToUrlGroup(group, url, 0x7654, 0));
    timeouts.Flags.Present = 1;
    timeouts.EntityBody = timeouts.RequestQueue = timeouts.DrainEntityBody = 30;
    timeouts.IdleConnection = timeouts.HeaderWait = 30;
    OK(HttpSetUrlGroupProperty(group, HttpServerTimeoutsProperty, &timeouts, sizeof(timeouts)));
    CHECK(HttpSetUrlGroupProperty(group, HttpServerTimeoutsProperty, &timeouts, 1) == ERROR_INVALID_PARAMETER);
    binding.Flags.Present = 1;
    binding.RequestQueueHandle = q;
    OK(HttpSetUrlGroupProperty(group, HttpServerBindingProperty, &binding, sizeof(binding)));
    fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CHECK(fd != INVALID_SOCKET);
    CHECK(!setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof(ms)));
    CHECK(!connect(fd, (struct sockaddr *)&addr, sizeof(addr)));
    n = snprintf(msg, sizeof(msg), "GET /return?test=ok HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\n\r\n", host, ntohs(addr.sin_port));
    CHECK(send(fd, msg, n, 0) == n);
    finish(thread, &r, ERROR_MORE_DATA);
    CHECK(r.request.RequestId != 0);
    ResetEvent(done);
    ZeroMemory(&async_read, sizeof(async_read));
    StartThreadpoolIo(io);
    status = HttpReceiveHttpRequest(q, r.request.RequestId, 0, &buffer.request, sizeof(buffer), NULL, &async_read);
    CHECK(!status || status == ERROR_IO_PENDING);
    CHECK(WaitForSingleObject(done, 3000) == WAIT_OBJECT_0 && !read_result);
    CHECK(buffer.request.UrlContext == 0x7654 && buffer.request.Verb == HttpVerbGET);
    CHECK(buffer.request.CookedUrl.QueryStringLength == 8 * sizeof(WCHAR));
    CHECK(!wcsncmp(buffer.request.CookedUrl.pQueryString, L"?test=ok", 8));
    response.StatusCode = 200;
    response.pReason = "OK";
    response.ReasonLength = 2;
    data.DataChunkType = HttpDataChunkFromMemory;
    data.FromMemory.pBuffer = (void *)"local-ok";
    data.FromMemory.BufferLength = 8;
    response.EntityChunkCount = 1;
    response.pEntityChunks = &data;
    ResetEvent(done);
    WaitForThreadpoolIoCallbacks(io, FALSE);
    ZeroMemory(&async_read, sizeof(async_read));
    StartThreadpoolIo(io);
    status = HttpSendHttpResponse(q, buffer.request.RequestId, 0, &response, NULL, NULL, NULL, 0, &async_read, NULL);
    CHECK(!status || status == ERROR_IO_PENDING);
    CHECK(WaitForSingleObject(done, 3000) == WAIT_OBJECT_0 && !read_result);
    n = 0;
    do {
        int chunk = recv(fd, reply + n, sizeof(reply) - 1 - n, 0);
        CHECK(chunk > 0);
        n += chunk;
        reply[n] = 0;
    } while (!strstr(reply,"\r\n\r\nlocal-ok"));
    CHECK(!strncmp(reply, "HTTP/1.1 200 ", 13));
    closesocket(fd);
    /* 另一個連線在應用程式尚未讀完標頭時取消。 */
    thread = start_receive(&r, q);
    fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CHECK(fd != INVALID_SOCKET);
    CHECK(!connect(fd, (struct sockaddr *)&addr, sizeof(addr)));
    CHECK(send(fd, msg, (int)strlen(msg), 0) == (int)strlen(msg));
    finish(thread, &r, ERROR_MORE_DATA);
    CHECK(r.request.RequestId != 0);
    WaitForThreadpoolIoCallbacks(io, FALSE);
    ResetEvent(done);
    ZeroMemory(&async_read, sizeof(async_read));
    StartThreadpoolIo(io);
    status = HttpCancelHttpRequest(q, r.request.RequestId, &async_read);
    CHECK(!status || status == ERROR_IO_PENDING);
    CHECK(WaitForSingleObject(done, 3000) == WAIT_OBJECT_0 && !read_result);
    CHECK(HttpCancelHttpRequest(q, 0, NULL) == ERROR_INVALID_PARAMETER);
    closesocket(fd);

    OK(HttpCreateRequestQueue(version, NULL, NULL, 0, &other));
    unrelated = start_receive(&second, other);
    pending = start_receive(&wait, q);
    OK(HttpCloseUrlGroup(group));
    OK(HttpShutdownRequestQueue(q));
    finish(pending, &wait, ERROR_OPERATION_ABORTED);
    CHECK(WaitForSingleObject(unrelated, 15) == WAIT_TIMEOUT);
    OK(HttpShutdownRequestQueue(other));
    finish(unrelated, &second, ERROR_OPERATION_ABORTED);
    OK(HttpCloseRequestQueue(other));
    CHECK(HttpReceiveHttpRequest(q, 0, 0, &r.request, sizeof(r.request), &bytes, NULL) == ERROR_OPERATION_ABORTED);
    OK(HttpShutdownRequestQueue(q));
    WaitForThreadpoolIoCallbacks(io, FALSE);
    CloseThreadpoolIo(io);
    CHECK(completions == 3 * (round+1));
    OK(HttpCloseRequestQueue(q));
    OK(HttpCloseServerSession(session));
}

int main(void)
{
    WSADATA ws;
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(!WSAStartup(MAKEWORD(2,2), &ws));
    OK(HttpInitialize(version, HTTP_INITIALIZE_SERVER, NULL));
    done = CreateEventW(NULL, TRUE, FALSE, NULL);
    CHECK(done);
    for (int i = 0; i < 8; ++i) run(i);
    CHECK(HttpShutdownRequestQueue(NULL) == ERROR_INVALID_PARAMETER);
    OK(HttpTerminate(HTTP_INITIALIZE_SERVER, NULL));
    CloseHandle(done);
    WSACleanup();
    printf("PASS 8 loopback replies, 8 request cancellations, %ld async completions, 16 cancelled receives\n", completions);
    return 0;
}
