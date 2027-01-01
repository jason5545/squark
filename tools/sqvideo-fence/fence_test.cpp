/* Regression for squark_wait_fence: a timed-out wait leaves an auto-reset event
 * that a later completion can still signal. The next wait must not mistake that
 * stale signal for its own fence value. Runs against a synthetic fence; no GPU. */
#include <windows.h>
#include <stdio.h>
#include "fence_wait.h"

struct FakeFence {
    CRITICAL_SECTION cs;
    volatile LONG64 completed;
    HANDLE waiter;
    UINT64 wait_value;

    FakeFence() : completed(0), waiter(nullptr), wait_value(0) { InitializeCriticalSection(&cs); }
    ~FakeFence() { DeleteCriticalSection(&cs); }

    UINT64 GetCompletedValue() { return (UINT64)InterlockedCompareExchange64(&completed, 0, 0); }
    HRESULT GetDeviceRemovedReason() { return S_OK; }
    void Signal(UINT64 value)
    {
        EnterCriticalSection(&cs);
        InterlockedExchange64(&completed, (LONG64)value);
        if (waiter && value >= wait_value) {
            SetEvent(waiter);
            waiter = nullptr;
        }
        LeaveCriticalSection(&cs);
    }
    HRESULT SetEventOnCompletion(UINT64 value, HANDLE event)
    {
        EnterCriticalSection(&cs);
        if (GetCompletedValue() >= value) {
            SetEvent(event);
            waiter = nullptr;
        } else {
            waiter = event;
            wait_value = value;
        }
        LeaveCriticalSection(&cs);
        return S_OK;
    }
};

struct DelayedSignal {
    FakeFence *fence;
    UINT64 value;
    DWORD delay_ms;
};

static DWORD WINAPI signal_later(void *arg)
{
    DelayedSignal *s = static_cast<DelayedSignal *>(arg);
    Sleep(s->delay_ms);
    s->fence->Signal(s->value);
    return 0;
}

/* The old Frame::wait body: it trusted WaitForSingleObject alone. */
static HRESULT old_wait(FakeFence *fence, HANDLE event, UINT64 value, DWORD timeout_ms)
{
    HRESULT hr;
    if (fence->GetCompletedValue() >= value)
        return S_OK;
    if (FAILED(hr = fence->SetEventOnCompletion(value, event)))
        return hr;
    if (WaitForSingleObject(event, timeout_ms) != WAIT_OBJECT_0)
        return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    return fence->GetDeviceRemovedReason();
}

int main(void)
{
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE th;
    DelayedSignal ds;
    ULONGLONG t0, elapsed;
    HRESULT hr;
    int fails = 0;

    if (!ev) return 10;

    /* Prime the stale signal: wait for 1 times out, then 1 completes after the timeout. */
    FakeFence f1;
    hr = old_wait(&f1, ev, 1, 60);
    printf("old timeout hr=%08lx\n", (unsigned long)hr);
    if (SUCCEEDED(hr)) fails++;
    f1.Signal(1);

    /* Old algorithm: waiting for 2 now returns at once on the stale signal. */
    ds = { &f1, 2, 250 };
    th = CreateThread(nullptr, 0, signal_later, &ds, 0, nullptr);
    t0 = GetTickCount64();
    hr = old_wait(&f1, ev, 2, 1500);
    elapsed = GetTickCount64() - t0;
    WaitForSingleObject(th, 2000);
    CloseHandle(th);
    printf("old next wait hr=%08lx elapsed=%llu completed=%llu\n", (unsigned long)hr,
           (unsigned long long)elapsed, (unsigned long long)f1.GetCompletedValue());
    if (FAILED(hr) || elapsed >= 100) fails++;

    /* Fixed helper: ignores the stale signal until the fence itself reaches 2. */
    FakeFence f2;
    hr = squark_wait_fence(&f2, ev, 1, 60);
    printf("new timeout hr=%08lx\n", (unsigned long)hr);
    if (hr != HRESULT_FROM_WIN32(ERROR_TIMEOUT)) fails++;
    f2.Signal(1);
    ds = { &f2, 2, 250 };
    th = CreateThread(nullptr, 0, signal_later, &ds, 0, nullptr);
    t0 = GetTickCount64();
    hr = squark_wait_fence(&f2, ev, 2, 1500);
    elapsed = GetTickCount64() - t0;
    WaitForSingleObject(th, 2000);
    CloseHandle(th);
    printf("new next wait hr=%08lx elapsed=%llu completed=%llu\n", (unsigned long)hr,
           (unsigned long long)elapsed, (unsigned long long)f2.GetCompletedValue());
    if (FAILED(hr) || elapsed < 180) fails++;

    /* Already completed and never completed cases. */
    FakeFence f3;
    f3.Signal(5);
    t0 = GetTickCount64();
    hr = squark_wait_fence(&f3, ev, 5, 500);
    elapsed = GetTickCount64() - t0;
    printf("already complete hr=%08lx elapsed=%llu\n", (unsigned long)hr, (unsigned long long)elapsed);
    if (FAILED(hr) || elapsed >= 100) fails++;

    FakeFence f4;
    t0 = GetTickCount64();
    hr = squark_wait_fence(&f4, ev, 1, 80);
    elapsed = GetTickCount64() - t0;
    printf("never complete hr=%08lx elapsed=%llu\n", (unsigned long)hr, (unsigned long long)elapsed);
    if (hr != HRESULT_FROM_WIN32(ERROR_TIMEOUT) || elapsed >= 400) fails++;

    CloseHandle(ev);
    printf("%s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
