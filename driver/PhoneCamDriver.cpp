/**
 * PhoneCam Pro — Virtual Camera Driver
 * =====================================
 * A DirectShow virtual camera filter for Windows.
 * Installs itself as a real system camera device — no OBS, no third-party software.
 * 
 * How it works:
 *   1. This DLL registers itself as a DirectShow Video Capture filter via COM.
 *   2. Windows adds it to the camera device list.
 *   3. Teams, Zoom, WhatsApp, Meet — every app sees it exactly like a webcam.
 *   4. Our Python server writes JPEG frames into a named shared memory segment.
 *   5. This driver reads from shared memory and pushes to the video stream.
 *
 * Build (requires Windows SDK + Visual C++ or MinGW):
 *   cl /LD PhoneCamDriver.cpp /link strmiids.lib ole32.lib oleaut32.lib uuid.lib
 *   OR with the provided build.bat
 *
 * Install:
 *   regsvr32 PhoneCamDriver.dll
 *
 * Uninstall:
 *   regsvr32 /u PhoneCamDriver.dll
 */

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <initguid.h>
#include <dshow.h>
#include <strmif.h>
#include <uuids.h>
#include <amvideo.h>
#include <dvdmedia.h>
#include <comdef.h>
#include <olectl.h>
#include <stdio.h>
#include <string.h>

/* ── Driver identity ─────────────────────────────────────────────────────── */
// Unique GUID for PhoneCam Pro virtual camera
// {A5A3A3A3-0000-0000-C000-000000000046}
DEFINE_GUID(CLSID_PhoneCamSource,
  0xa5a3a3a3, 0x0000, 0x0000, 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);

#define PHONECAM_NAME        L"PhoneCam Pro Virtual Camera"
#define PHONECAM_DESCRIPTION L"PhoneCam Pro — Use your phone as a system webcam"
#define PHONECAM_VERSION     L"3.0.0"
#define SHARED_MEM_NAME      "PhoneCamSharedMemory"
#define SHARED_MEM_SIZE      (1280 * 720 * 3 + 64)  // max frame + header

/* ── Video format ─────────────────────────────────────────────────────────── */
#define CAM_WIDTH   1280
#define CAM_HEIGHT  720
#define CAM_FPS     30
#define CAM_BPP     24   // RGB24

/* ── Shared memory layout ─────────────────────────────────────────────────── */
#pragma pack(push, 1)
typedef struct {
    volatile LONG  frame_ready;    // 1 = new frame available
    volatile DWORD frame_id;       // increments with each frame
    volatile int   width;
    volatile int   height;
    volatile int   stride;
    volatile DWORD data_size;
    BYTE           data[1280 * 720 * 3];
} SharedFrame;
#pragma pack(pop)

/* ── Forward declarations ─────────────────────────────────────────────────── */
class PhoneCamFilter;
class PhoneCamPin;

/* ── DLL module handle ───────────────────────────────────────────────────── */
static HMODULE g_hModule = NULL;
static long    g_cRef    = 0;

BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD dwReason, LPVOID) {
    if (dwReason == DLL_PROCESS_ATTACH) {
        g_hModule = hInstance;
        DisableThreadLibraryCalls(hInstance);
    }
    return TRUE;
}

/* ══════════════════════════════════════════════════════════════════════════
   PhoneCamPin — Output pin that delivers video frames
══════════════════════════════════════════════════════════════════════════ */
class PhoneCamPin : public IPin, public IMemInputPin {
public:
    PhoneCamFilter*   m_pFilter;
    IMemAllocator*    m_pAllocator;
    IMemInputPin*     m_pInputPin;
    IPin*             m_pConnected;
    AM_MEDIA_TYPE     m_mt;
    REFERENCE_TIME    m_rtStart;
    DWORD             m_dwLastFrameId;
    HANDLE            m_hSharedMem;
    SharedFrame*      m_pShared;
    HANDLE            m_hThread;
    volatile bool     m_bRunning;
    long              m_cRef;
    CRITICAL_SECTION  m_cs;

    PhoneCamPin(PhoneCamFilter* pFilter) :
        m_pFilter(pFilter), m_pAllocator(NULL), m_pInputPin(NULL),
        m_pConnected(NULL), m_rtStart(0), m_dwLastFrameId(0),
        m_hSharedMem(NULL), m_pShared(NULL),
        m_hThread(NULL), m_bRunning(false), m_cRef(1) {
        InitializeCriticalSection(&m_cs);
        ZeroMemory(&m_mt, sizeof(m_mt));
        BuildMediaType();
    }

    ~PhoneCamPin() {
        FreeMediaType(m_mt);
        DeleteCriticalSection(&m_cs);
        CloseSharedMemory();
    }

    void BuildMediaType() {
        // RGB24 video format
        VIDEOINFOHEADER* pvih = (VIDEOINFOHEADER*)CoTaskMemAlloc(sizeof(VIDEOINFOHEADER));
        if (!pvih) return;
        ZeroMemory(pvih, sizeof(VIDEOINFOHEADER));

        pvih->AvgTimePerFrame = (REFERENCE_TIME)(10000000.0 / CAM_FPS);
        pvih->bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        pvih->bmiHeader.biWidth       = CAM_WIDTH;
        pvih->bmiHeader.biHeight      = CAM_HEIGHT;  // positive = top-down
        pvih->bmiHeader.biPlanes      = 1;
        pvih->bmiHeader.biBitCount    = CAM_BPP;
        pvih->bmiHeader.biCompression = BI_RGB;
        pvih->bmiHeader.biSizeImage   = CAM_WIDTH * CAM_HEIGHT * (CAM_BPP / 8);

        m_mt.majortype            = MEDIATYPE_Video;
        m_mt.subtype              = MEDIASUBTYPE_RGB24;
        m_mt.bFixedSizeSamples    = TRUE;
        m_mt.bTemporalCompression = FALSE;
        m_mt.lSampleSize          = pvih->bmiHeader.biSizeImage;
        m_mt.formattype           = FORMAT_VideoInfo;
        m_mt.cbFormat             = sizeof(VIDEOINFOHEADER);
        m_mt.pbFormat             = (BYTE*)pvih;
    }

    void FreeMediaType(AM_MEDIA_TYPE& mt) {
        if (mt.cbFormat && mt.pbFormat) {
            CoTaskMemFree(mt.pbFormat);
            mt.pbFormat = NULL;
            mt.cbFormat = 0;
        }
    }

    bool OpenSharedMemory() {
        m_hSharedMem = OpenFileMappingA(FILE_MAP_READ, FALSE, SHARED_MEM_NAME);
        if (!m_hSharedMem) {
            // Create it if server hasn't yet — server will write into it
            m_hSharedMem = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL,
                PAGE_READWRITE, 0, SHARED_MEM_SIZE, SHARED_MEM_NAME);
        }
        if (!m_hSharedMem) return false;
        m_pShared = (SharedFrame*)MapViewOfFile(m_hSharedMem, FILE_MAP_ALL_ACCESS, 0, 0, 0);
        return m_pShared != NULL;
    }

    void CloseSharedMemory() {
        if (m_pShared)   { UnmapViewOfFile(m_pShared); m_pShared = NULL; }
        if (m_hSharedMem){ CloseHandle(m_hSharedMem);  m_hSharedMem = NULL; }
    }

    /* ── Streaming thread ── */
    static DWORD WINAPI StreamThread(LPVOID pv) {
        return ((PhoneCamPin*)pv)->StreamLoop();
    }

    DWORD StreamLoop() {
        DWORD frameInterval = 1000 / CAM_FPS;
        BYTE* blank = new BYTE[CAM_WIDTH * CAM_HEIGHT * 3];
        // Fill blank with dark frame + "Waiting for phone..." text pattern
        memset(blank, 20, CAM_WIDTH * CAM_HEIGHT * 3);

        while (m_bRunning) {
            DWORD t0 = GetTickCount();

            IMediaSample* pSample = NULL;
            HRESULT hr = m_pAllocator->GetBuffer(&pSample, NULL, NULL, 0);
            if (SUCCEEDED(hr) && pSample) {
                BYTE* pData = NULL;
                pSample->GetPointer(&pData);

                if (pData) {
                    long cbData = pSample->GetSize();
                    int  needed = CAM_WIDTH * CAM_HEIGHT * 3;

                    if (m_pShared && m_pShared->frame_ready &&
                        m_pShared->frame_id != m_dwLastFrameId &&
                        m_pShared->data_size <= (DWORD)min(cbData, needed)) {
                        // New frame from phone — copy it
                        memcpy(pData, m_pShared->data, m_pShared->data_size);
                        m_dwLastFrameId = m_pShared->frame_id;
                    } else {
                        // No frame yet — send blank
                        memcpy(pData, blank, min(cbData, needed));
                    }
                }

                // Set timestamps
                REFERENCE_TIME rtEnd = m_rtStart + (REFERENCE_TIME)(10000000.0 / CAM_FPS);
                pSample->SetTime(&m_rtStart, &rtEnd);
                pSample->SetSyncPoint(TRUE);
                m_rtStart = rtEnd;

                if (m_pInputPin) m_pInputPin->Receive(pSample);
                pSample->Release();
            }

            // Pace to target FPS
            DWORD elapsed = GetTickCount() - t0;
            if (elapsed < frameInterval) Sleep(frameInterval - elapsed);
        }

        delete[] blank;
        return 0;
    }

    HRESULT StartStreaming() {
        if (m_bRunning) return S_OK;
        OpenSharedMemory();
        m_bRunning = true;
        m_rtStart  = 0;
        m_hThread = CreateThread(NULL, 0, StreamThread, this, 0, NULL);
        return m_hThread ? S_OK : E_FAIL;
    }

    HRESULT StopStreaming() {
        m_bRunning = false;
        if (m_hThread) {
            WaitForSingleObject(m_hThread, 3000);
            CloseHandle(m_hThread);
            m_hThread = NULL;
        }
        CloseSharedMemory();
        return S_OK;
    }

    /* ── IUnknown ── */
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IPin) { *ppv = (IPin*)this; }
        else if (riid == IID_IMemInputPin)             { *ppv = (IMemInputPin*)this; }
        else { *ppv = NULL; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef()  { return InterlockedIncrement(&m_cRef); }
    STDMETHODIMP_(ULONG) Release() {
        LONG r = InterlockedDecrement(&m_cRef);
        if (r == 0) delete this;
        return r;
    }

    /* ── IPin ── */
    STDMETHODIMP Connect(IPin* pReceivePin, const AM_MEDIA_TYPE* pmt) {
        if (!pReceivePin) return E_POINTER;
        EnterCriticalSection(&m_cs);

        // Check media type compatibility
        IMemInputPin* pInput = NULL;
        HRESULT hr = pReceivePin->QueryInterface(IID_IMemInputPin, (void**)&pInput);
        if (FAILED(hr)) { LeaveCriticalSection(&m_cs); return hr; }

        hr = pReceivePin->ReceiveConnection((IPin*)this, &m_mt);
        if (FAILED(hr)) { pInput->Release(); LeaveCriticalSection(&m_cs); return hr; }

        // Set up allocator
        ALLOCATOR_PROPERTIES props = {4, (long)m_mt.lSampleSize, 1, 0};
        ALLOCATOR_PROPERTIES actual;
        IMemAllocator* pAlloc = NULL;
        hr = pInput->GetAllocator(&pAlloc);
        if (FAILED(hr)) CoCreateInstance(CLSID_MemoryAllocator, NULL, CLSCTX_INPROC,
                                         IID_IMemAllocator, (void**)&pAlloc);
        if (pAlloc) {
            pAlloc->SetProperties(&props, &actual);
            pAlloc->Commit();
            if (m_pAllocator) m_pAllocator->Release();
            m_pAllocator = pAlloc;
            pInput->NotifyAllocator(pAlloc, FALSE);
        }

        if (m_pInputPin) m_pInputPin->Release();
        m_pInputPin  = pInput;
        m_pConnected = pReceivePin;
        m_pConnected->AddRef();

        LeaveCriticalSection(&m_cs);
        return S_OK;
    }

    STDMETHODIMP ReceiveConnection(IPin*, const AM_MEDIA_TYPE*) { return E_UNEXPECTED; }
    STDMETHODIMP Disconnect() {
        EnterCriticalSection(&m_cs);
        StopStreaming();
        if (m_pInputPin)  { m_pInputPin->Release();  m_pInputPin  = NULL; }
        if (m_pConnected) { m_pConnected->Release(); m_pConnected = NULL; }
        if (m_pAllocator) { m_pAllocator->Decommit(); m_pAllocator->Release(); m_pAllocator = NULL; }
        LeaveCriticalSection(&m_cs);
        return S_OK;
    }
    STDMETHODIMP ConnectedTo(IPin** ppPin) {
        if (!ppPin) return E_POINTER;
        *ppPin = m_pConnected;
        if (*ppPin) { (*ppPin)->AddRef(); return S_OK; }
        return VFW_E_NOT_CONNECTED;
    }
    STDMETHODIMP ConnectionMediaType(AM_MEDIA_TYPE* pmt) {
        if (!pmt) return E_POINTER;
        *pmt = m_mt;
        return S_OK;
    }
    STDMETHODIMP QueryPinInfo(PIN_INFO* pInfo) {
        if (!pInfo) return E_POINTER;
        pInfo->pFilter = (IBaseFilter*)m_pFilter;
        if (pInfo->pFilter) pInfo->pFilter->AddRef();
        pInfo->dir = PINDIR_OUTPUT;
        lstrcpyW(pInfo->achName, L"Output");
        return S_OK;
    }
    STDMETHODIMP QueryDirection(PIN_DIRECTION* pDir) {
        if (!pDir) return E_POINTER;
        *pDir = PINDIR_OUTPUT;
        return S_OK;
    }
    STDMETHODIMP QueryId(LPWSTR* pId) {
        if (!pId) return E_POINTER;
        *pId = (LPWSTR)CoTaskMemAlloc(14);
        if (!*pId) return E_OUTOFMEMORY;
        lstrcpyW(*pId, L"Output");
        return S_OK;
    }
    STDMETHODIMP QueryAccept(const AM_MEDIA_TYPE* pmt) { return S_OK; }
    STDMETHODIMP EnumMediaTypes(IEnumMediaTypes** ppEnum) { return E_NOTIMPL; }
    STDMETHODIMP QueryInternalConnections(IPin**, ULONG*) { return E_NOTIMPL; }
    STDMETHODIMP EndOfStream()  { return S_OK; }
    STDMETHODIMP BeginFlush()   { return S_OK; }
    STDMETHODIMP EndFlush()     { return S_OK; }
    STDMETHODIMP NewSegment(REFERENCE_TIME, REFERENCE_TIME, double) { return S_OK; }

    /* ── IMemInputPin (not used — we push) ── */
    STDMETHODIMP GetAllocator(IMemAllocator** pp) { return E_NOTIMPL; }
    STDMETHODIMP NotifyAllocator(IMemAllocator*, BOOL) { return S_OK; }
    STDMETHODIMP GetAllocatorRequirements(ALLOCATOR_PROPERTIES*) { return E_NOTIMPL; }
    STDMETHODIMP Receive(IMediaSample*) { return E_UNEXPECTED; }
    STDMETHODIMP ReceiveMultiple(IMediaSample**, long, long*) { return E_UNEXPECTED; }
    STDMETHODIMP ReceiveCanBlock() { return S_FALSE; }
};

/* ══════════════════════════════════════════════════════════════════════════
   PhoneCamFilter — The DirectShow filter (the "camera")
══════════════════════════════════════════════════════════════════════════ */
class PhoneCamFilter : public IBaseFilter, public IAMStreamConfig, public IKsPropertySet {
public:
    PhoneCamPin*   m_pPin;
    IFilterGraph*  m_pGraph;
    FILTER_STATE   m_State;
    long           m_cRef;
    CRITICAL_SECTION m_cs;

    PhoneCamFilter() : m_pGraph(NULL), m_State(State_Stopped), m_cRef(1) {
        InitializeCriticalSection(&m_cs);
        m_pPin = new PhoneCamPin(this);
    }
    ~PhoneCamFilter() {
        if (m_pPin) m_pPin->Release();
        DeleteCriticalSection(&m_cs);
    }

    /* ── IUnknown ── */
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) {
        if (!ppv) return E_POINTER;
        if      (riid == IID_IUnknown || riid == IID_IBaseFilter || riid == IID_IMediaFilter)
                                             { *ppv = (IBaseFilter*)this; }
        else if (riid == IID_IAMStreamConfig){ *ppv = (IAMStreamConfig*)this; }
        else if (riid == IID_IKsPropertySet) { *ppv = (IKsPropertySet*)this; }
        else { *ppv = NULL; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef()  { return InterlockedIncrement(&m_cRef); }
    STDMETHODIMP_(ULONG) Release() {
        LONG r = InterlockedDecrement(&m_cRef);
        if (r == 0) delete this;
        return r;
    }

    /* ── IBaseFilter ── */
    STDMETHODIMP GetClassID(CLSID* pCLSID) {
        if (!pCLSID) return E_POINTER;
        *pCLSID = CLSID_PhoneCamSource;
        return S_OK;
    }
    STDMETHODIMP Stop() {
        EnterCriticalSection(&m_cs);
        m_pPin->StopStreaming();
        m_State = State_Stopped;
        LeaveCriticalSection(&m_cs);
        return S_OK;
    }
    STDMETHODIMP Pause() {
        EnterCriticalSection(&m_cs);
        m_State = State_Paused;
        LeaveCriticalSection(&m_cs);
        return S_OK;
    }
    STDMETHODIMP Run(REFERENCE_TIME) {
        EnterCriticalSection(&m_cs);
        m_State = State_Running;
        m_pPin->StartStreaming();
        LeaveCriticalSection(&m_cs);
        return S_OK;
    }
    STDMETHODIMP GetState(DWORD, FILTER_STATE* pState) {
        if (!pState) return E_POINTER;
        *pState = m_State;
        return S_OK;
    }
    STDMETHODIMP SetSyncSource(IReferenceClock*) { return S_OK; }
    STDMETHODIMP GetSyncSource(IReferenceClock** pp) { if (pp) *pp = NULL; return S_OK; }
    STDMETHODIMP EnumPins(IEnumPins** ppEnum) { return E_NOTIMPL; }
    STDMETHODIMP FindPin(LPCWSTR, IPin** pp) { if (pp) *pp = NULL; return E_NOTIMPL; }
    STDMETHODIMP QueryFilterInfo(FILTER_INFO* pInfo) {
        if (!pInfo) return E_POINTER;
        lstrcpyW(pInfo->achName, PHONECAM_NAME);
        pInfo->pGraph = m_pGraph;
        if (m_pGraph) m_pGraph->AddRef();
        return S_OK;
    }
    STDMETHODIMP JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR) {
        m_pGraph = pGraph;
        return S_OK;
    }
    STDMETHODIMP QueryVendorInfo(LPWSTR*) { return E_NOTIMPL; }

    /* ── IAMStreamConfig ── */
    STDMETHODIMP SetFormat(AM_MEDIA_TYPE*) { return S_OK; }
    STDMETHODIMP GetFormat(AM_MEDIA_TYPE** ppmt) {
        if (!ppmt) return E_POINTER;
        *ppmt = (AM_MEDIA_TYPE*)CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE));
        if (!*ppmt) return E_OUTOFMEMORY;
        **ppmt = m_pPin->m_mt;
        return S_OK;
    }
    STDMETHODIMP GetNumberOfCapabilities(int* pCount, int* pSize) {
        if (pCount) *pCount = 1;
        if (pSize)  *pSize  = sizeof(VIDEO_STREAM_CONFIG_CAPS);
        return S_OK;
    }
    STDMETHODIMP GetStreamCaps(int, AM_MEDIA_TYPE** ppmt, BYTE* pSCC) {
        return GetFormat(ppmt);
    }

    /* ── IKsPropertySet (required for some apps to accept the camera) ── */
    STDMETHODIMP Set(REFGUID, DWORD, LPVOID, DWORD, LPVOID, DWORD) { return E_NOTIMPL; }
    STDMETHODIMP Get(REFGUID guidPropSet, DWORD dwPropID,
                     LPVOID, DWORD, LPVOID pPropData, DWORD cbPropData, DWORD* pcbReturned) {
        // PROPSETID_Pin / AMPROPERTY_PIN_CATEGORY
        if (guidPropSet != AMPROPSETID_Pin) return E_PROP_SET_UNSUPPORTED;
        if (dwPropID    != AMPROPERTY_PIN_CATEGORY) return E_PROP_ID_UNSUPPORTED;
        if (cbPropData < sizeof(GUID)) return E_UNEXPECTED;
        *(GUID*)pPropData = PIN_CATEGORY_CAPTURE;
        if (pcbReturned) *pcbReturned = sizeof(GUID);
        return S_OK;
    }
    STDMETHODIMP QuerySupported(REFGUID guidPropSet, DWORD dwPropID, DWORD* pTypeSupport) {
        if (guidPropSet != AMPROPSETID_Pin) return E_PROP_SET_UNSUPPORTED;
        if (dwPropID    != AMPROPERTY_PIN_CATEGORY) return E_PROP_ID_UNSUPPORTED;
        if (pTypeSupport) *pTypeSupport = KSPROPERTY_SUPPORT_GET;
        return S_OK;
    }
};

/* ══════════════════════════════════════════════════════════════════════════
   Class Factory
══════════════════════════════════════════════════════════════════════════ */
class PhoneCamClassFactory : public IClassFactory {
    long m_cRef;
public:
    PhoneCamClassFactory() : m_cRef(1) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) { *ppv = this; AddRef(); return S_OK; }
        *ppv = NULL; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef()  { return InterlockedIncrement(&m_cRef); }
    STDMETHODIMP_(ULONG) Release() {
        LONG r = InterlockedDecrement(&m_cRef);
        if (r == 0) delete this;
        return r;
    }
    STDMETHODIMP CreateInstance(IUnknown* pOuter, REFIID riid, void** ppv) {
        if (!ppv) return E_POINTER;
        if (pOuter) return CLASS_E_NOAGGREGATION;
        PhoneCamFilter* p = new PhoneCamFilter();
        if (!p) return E_OUTOFMEMORY;
        HRESULT hr = p->QueryInterface(riid, ppv);
        p->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL fLock) {
        fLock ? InterlockedIncrement(&g_cRef) : InterlockedDecrement(&g_cRef);
        return S_OK;
    }
};

/* ══════════════════════════════════════════════════════════════════════════
   DLL Exports — COM registration
══════════════════════════════════════════════════════════════════════════ */
STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    if (rclsid != CLSID_PhoneCamSource) return CLASS_E_CLASSNOTAVAILABLE;
    PhoneCamClassFactory* pCF = new PhoneCamClassFactory();
    if (!pCF) return E_OUTOFMEMORY;
    HRESULT hr = pCF->QueryInterface(riid, ppv);
    pCF->Release();
    return hr;
}

STDAPI DllCanUnloadNow() {
    return g_cRef == 0 ? S_OK : S_FALSE;
}

/* Helper: write a registry string value */
static HRESULT SetRegStr(HKEY hKey, LPCWSTR name, LPCWSTR val) {
    DWORD len = (DWORD)((lstrlenW(val) + 1) * sizeof(WCHAR));
    return HRESULT_FROM_WIN32(RegSetValueExW(hKey, name, 0, REG_SZ, (BYTE*)val, len));
}

STDAPI DllRegisterServer() {
    WCHAR szPath[MAX_PATH];
    GetModuleFileNameW(g_hModule, szPath, MAX_PATH);

    WCHAR clsidStr[64];
    StringFromGUID2(CLSID_PhoneCamSource, clsidStr, 64);

    HKEY hKey, hSub;
    WCHAR keyPath[256];

    /* 1. Register CLSID */
    wsprintfW(keyPath, L"CLSID\\%s", clsidStr);
    RegCreateKeyExW(HKEY_CLASSES_ROOT, keyPath, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL);
    SetRegStr(hKey, NULL, PHONECAM_NAME);
    RegCloseKey(hKey);

    wsprintfW(keyPath, L"CLSID\\%s\\InprocServer32", clsidStr);
    RegCreateKeyExW(HKEY_CLASSES_ROOT, keyPath, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL);
    SetRegStr(hKey, NULL, szPath);
    SetRegStr(hKey, L"ThreadingModel", L"Both");
    RegCloseKey(hKey);

    /* 2. Register as a Video Capture Device in DirectShow */
    wsprintfW(keyPath, L"CLSID\\{860BB310-5D01-11d0-BD3B-00A0C911CE86}\\Instance\\%s", clsidStr);
    RegCreateKeyExW(HKEY_CLASSES_ROOT, keyPath, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL);
    SetRegStr(hKey, L"FriendlyName", PHONECAM_NAME);
    SetRegStr(hKey, L"Description",  PHONECAM_DESCRIPTION);

    // CLSID value
    BYTE clsidBytes[16];
    GUID guid = CLSID_PhoneCamSource;
    memcpy(clsidBytes, &guid, 16);
    RegSetValueExW(hKey, L"CLSID", 0, REG_SZ, (BYTE*)clsidStr,
                   (DWORD)((lstrlenW(clsidStr)+1)*sizeof(WCHAR)));
    RegCloseKey(hKey);

    /* 3. Add to Media category */
    wsprintfW(keyPath, L"CLSID\\{4EFE2452-168A-11d1-BC76-00C04FB9453B}\\Instance\\%s", clsidStr);
    RegCreateKeyExW(HKEY_CLASSES_ROOT, keyPath, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL);
    SetRegStr(hKey, L"FriendlyName", PHONECAM_NAME);
    SetRegStr(hKey, L"CLSID", clsidStr);
    RegCloseKey(hKey);

    return S_OK;
}

STDAPI DllUnregisterServer() {
    WCHAR clsidStr[64];
    StringFromGUID2(CLSID_PhoneCamSource, clsidStr, 64);

    WCHAR keyPath[256];

    wsprintfW(keyPath, L"CLSID\\{860BB310-5D01-11d0-BD3B-00A0C911CE86}\\Instance\\%s", clsidStr);
    RegDeleteKeyW(HKEY_CLASSES_ROOT, keyPath);

    wsprintfW(keyPath, L"CLSID\\{4EFE2452-168A-11d1-BC76-00C04FB9453B}\\Instance\\%s", clsidStr);
    RegDeleteKeyW(HKEY_CLASSES_ROOT, keyPath);

    wsprintfW(keyPath, L"CLSID\\%s\\InprocServer32", clsidStr);
    RegDeleteKeyW(HKEY_CLASSES_ROOT, keyPath);

    wsprintfW(keyPath, L"CLSID\\%s", clsidStr);
    RegDeleteKeyW(HKEY_CLASSES_ROOT, keyPath);

    return S_OK;
}
