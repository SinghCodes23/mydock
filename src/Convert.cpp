#include "Convert.h"

#include <objbase.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <oleauto.h>

#include <thread>
#include <vector>

namespace mydock {

namespace {

std::wstring Ext(const std::wstring& p) {
    const size_t d = p.find_last_of(L'.'), s = p.find_last_of(L"\\/");
    if (d == std::wstring::npos || (s != std::wstring::npos && d < s)) return L"";
    std::wstring e = p.substr(d);
    for (auto& c : e) c = (wchar_t)towlower(c);
    return e;
}

bool In(const std::wstring& e, std::initializer_list<const wchar_t*> l) {
    for (const wchar_t* x : l) if (e == x) return true;
    return false;
}

// "report.docx" -> "report.pdf", and "report (2).pdf" when it already exists (never overwrites).
std::wstring OutPath(const std::wstring& src, const wchar_t* ext) {
    const size_t d = src.find_last_of(L'.');
    const std::wstring stem = d == std::wstring::npos ? src : src.substr(0, d);
    std::wstring o = stem + ext;
    for (int i = 2; GetFileAttributesW(o.c_str()) != INVALID_FILE_ATTRIBUTES && i < 100; ++i)
        o = stem + L" (" + std::to_wstring(i) + L")" + ext;
    return o;
}

// ---- tiny late-bound IDispatch helper ---------------------------------------------------------------------------
struct Obj {
    IDispatch* p = nullptr;
    Obj() = default;
    explicit Obj(IDispatch* d) : p(d) {}
    Obj(const Obj&) = delete;
    Obj& operator=(const Obj&) = delete;
    Obj(Obj&& o) noexcept : p(o.p) { o.p = nullptr; }
    ~Obj() { if (p) p->Release(); }
    explicit operator bool() const { return p != nullptr; }
};

HRESULT Invoke(IDispatch* d, WORD flags, const wchar_t* name, std::vector<VARIANT> args, VARIANT* ret) {
    if (!d) return E_POINTER;
    DISPID id;
    LPOLESTR n = const_cast<LPOLESTR>(name);
    HRESULT hr = d->GetIDsOfNames(IID_NULL, &n, 1, LOCALE_USER_DEFAULT, &id);
    if (FAILED(hr)) return hr;
    std::vector<VARIANT> rev(args.rbegin(), args.rend());  // IDispatch wants the arguments last-to-first
    DISPPARAMS dp{rev.empty() ? nullptr : rev.data(), nullptr, (UINT)rev.size(), 0};
    DISPID put = DISPID_PROPERTYPUT;
    if (flags & DISPATCH_PROPERTYPUT) { dp.rgdispidNamedArgs = &put; dp.cNamedArgs = 1; }
    EXCEPINFO ex{};
    UINT argErr = 0;
    hr = d->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, flags, &dp, ret, &ex, &argErr);
    if (FAILED(hr)) { SysFreeString(ex.bstrSource); SysFreeString(ex.bstrDescription); SysFreeString(ex.bstrHelpFile); }
    return hr;
}

VARIANT Str(const std::wstring& s) { VARIANT v; VariantInit(&v); v.vt = VT_BSTR; v.bstrVal = SysAllocString(s.c_str()); return v; }
VARIANT Int(long n) { VARIANT v; VariantInit(&v); v.vt = VT_I4; v.lVal = n; return v; }
VARIANT Bool(bool b) { VARIANT v; VariantInit(&v); v.vt = VT_BOOL; v.boolVal = b ? VARIANT_TRUE : VARIANT_FALSE; return v; }
void Free(std::vector<VARIANT>& a) { for (auto& v : a) VariantClear(&v); }

HRESULT Call(IDispatch* d, const wchar_t* name, std::vector<VARIANT> a, Obj* out = nullptr) {
    VARIANT r; VariantInit(&r);
    const HRESULT hr = Invoke(d, DISPATCH_METHOD, name, a, &r);
    Free(a);
    if (SUCCEEDED(hr) && out && r.vt == VT_DISPATCH && r.pdispVal) { r.pdispVal->AddRef(); out->p = r.pdispVal; }
    VariantClear(&r);
    return hr;
}

HRESULT Get(IDispatch* d, const wchar_t* name, Obj& out) {
    VARIANT r; VariantInit(&r);
    const HRESULT hr = Invoke(d, DISPATCH_PROPERTYGET, name, {}, &r);
    if (SUCCEEDED(hr) && r.vt == VT_DISPATCH && r.pdispVal) { r.pdispVal->AddRef(); out.p = r.pdispVal; }
    VariantClear(&r);
    return hr;
}

HRESULT Put(IDispatch* d, const wchar_t* name, VARIANT v) {
    VARIANT r; VariantInit(&r);
    const HRESULT hr = Invoke(d, DISPATCH_PROPERTYPUT, name, {v}, &r);
    VariantClear(&v);
    return hr;
}

bool Start(const wchar_t* progId, Obj& app) {
    CLSID clsid;
    if (FAILED(CLSIDFromProgID(progId, &clsid))) return false;
    IDispatch* d = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_IDispatch, (void**)&d)) || !d) return false;
    app.p = d;
    return true;
}

// Returns "" on success or the reason.
std::wstring Word(const std::wstring& in, const std::wstring& out, int fmt) {
    Obj app;
    if (!Start(L"Word.Application", app)) return L"Microsoft Word is not installed";
    Put(app.p, L"Visible", Bool(false));
    Put(app.p, L"DisplayAlerts", Int(0));
    Obj docs, doc;
    Get(app.p, L"Documents", docs);
    // Open(FileName, ConfirmConversions=false, ReadOnly=true): a PDF opens without Word's "convert?" question
    HRESULT hr = Call(docs.p, L"Open", {Str(in), Bool(false), Bool(true)}, &doc);
    std::wstring err;
    if (FAILED(hr) || !doc) err = L"Word could not open the file";
    else if (FAILED(Call(doc.p, L"SaveAs2", {Str(out), Int(fmt)}))) err = L"Word could not save the result";
    if (doc) Call(doc.p, L"Close", {Int(0)});
    Call(app.p, L"Quit", {Int(0)});
    return err;
}

std::wstring Excel(const std::wstring& in, const std::wstring& out) {
    Obj app;
    if (!Start(L"Excel.Application", app)) return L"Microsoft Excel is not installed";
    Put(app.p, L"Visible", Bool(false));
    Put(app.p, L"DisplayAlerts", Bool(false));
    Obj books, book;
    Get(app.p, L"Workbooks", books);
    HRESULT hr = Call(books.p, L"Open", {Str(in), Int(0), Bool(true)}, &book);
    std::wstring err;
    if (FAILED(hr) || !book) err = L"Excel could not open the file";
    else if (FAILED(Call(book.p, L"ExportAsFixedFormat", {Int(0), Str(out)}))) err = L"Excel could not save the result";
    if (book) Call(book.p, L"Close", {Bool(false)});
    Call(app.p, L"Quit", {});
    return err;
}

std::wstring PowerPoint(const std::wstring& in, const std::wstring& out) {
    Obj app;
    if (!Start(L"PowerPoint.Application", app)) return L"Microsoft PowerPoint is not installed";
    Obj pres, p;
    Get(app.p, L"Presentations", pres);
    // Open(FileName, ReadOnly=true, Untitled=false, WithWindow=false)
    HRESULT hr = Call(pres.p, L"Open", {Str(in), Int(-1), Int(0), Int(0)}, &p);
    std::wstring err;
    if (FAILED(hr) || !p) err = L"PowerPoint could not open the file";
    else if (FAILED(Call(p.p, L"SaveAs", {Str(out), Int(32)}))) err = L"PowerPoint could not save the result";
    if (p) Call(p.p, L"Close", {});
    Call(app.p, L"Quit", {});
    return err;
}

}  // namespace

std::wstring PictureToJpg(const std::wstring& src, const uint8_t* data, size_t n, const std::wstring& outJpg) {
    IWICImagingFactory* fac = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) return L"Picture tools are not available";
    IWICBitmapDecoder* dec = nullptr;
    IWICStream* mem = nullptr;
    HRESULT hr;
    if (data) {
        fac->CreateStream(&mem);
        hr = mem ? mem->InitializeFromMemory(const_cast<uint8_t*>(data), (DWORD)n) : E_FAIL;
        if (SUCCEEDED(hr)) hr = fac->CreateDecoderFromStream(mem, nullptr, WICDecodeMetadataCacheOnDemand, &dec);
    } else {
        hr = fac->CreateDecoderFromFilename(src.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec);
    }
    std::wstring err;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* cv = nullptr;
    if (FAILED(hr) || !dec || FAILED(dec->GetFrame(0, &fr))) err = L"This picture format cannot be read here";
    UINT w = 0, h = 0;
    std::vector<BYTE> px;
    if (err.empty()) {
        fr->GetSize(&w, &h);
        fac->CreateFormatConverter(&cv);
        if (!cv || FAILED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) err = L"Could not read the picture";
        else {
            px.resize((size_t)w * h * 4);
            if (FAILED(cv->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()))) err = L"Could not read the picture";
        }
    }
    if (err.empty()) {  // flatten onto white, drop alpha
        std::vector<BYTE> rgb((size_t)w * h * 3);
        for (size_t i = 0, n3 = (size_t)w * h; i < n3; ++i) {
            const unsigned a = px[i * 4 + 3];
            for (int c = 0; c < 3; ++c) rgb[i * 3 + (size_t)c] = (BYTE)((px[i * 4 + (size_t)c] * a + 255u * (255u - a)) / 255u);
        }
        IWICStream* out = nullptr;
        IWICBitmapEncoder* enc = nullptr;
        IWICBitmapFrameEncode* fe = nullptr;
        IPropertyBag2* bag = nullptr;
        fac->CreateStream(&out);
        bool ok = out && SUCCEEDED(out->InitializeFromFilename(outJpg.c_str(), GENERIC_WRITE)) &&
                  SUCCEEDED(fac->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) && SUCCEEDED(enc->Initialize(out, WICBitmapEncoderNoCache)) &&
                  SUCCEEDED(enc->CreateNewFrame(&fe, &bag));
        if (ok) {
            PROPBAG2 opt{};
            opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
            VARIANT q;
            VariantInit(&q);
            q.vt = VT_R4;
            q.fltVal = 0.92f;
            bag->Write(1, &opt, &q);
            WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
            ok = SUCCEEDED(fe->Initialize(bag)) && SUCCEEDED(fe->SetSize(w, h)) && SUCCEEDED(fe->SetPixelFormat(&pf)) &&
                 SUCCEEDED(fe->WritePixels(h, w * 3, (UINT)rgb.size(), rgb.data())) && SUCCEEDED(fe->Commit()) && SUCCEEDED(enc->Commit());
        }
        if (!ok) err = L"Could not write the JPG";
        if (bag) bag->Release();
        if (fe) fe->Release();
        if (enc) enc->Release();
        if (out) out->Release();
    }
    if (cv) cv->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    if (mem) mem->Release();
    fac->Release();
    return err;
}

bool ConvertOptions(const std::wstring& path, bool& toPdf, bool& toDocx, bool& toJpg) {
    const std::wstring e = Ext(path);
    toJpg = In(e, {L".png", L".bmp", L".gif", L".tif", L".tiff", L".heic", L".heif", L".webp", L".pdf", L".doc", L".docx", L".rtf", L".odt",
                   L".xls", L".xlsx", L".ppt", L".pptx"});
    toPdf = In(e, {L".doc", L".docx", L".rtf", L".txt", L".odt", L".xls", L".xlsx", L".csv", L".ppt", L".pptx"});
    toDocx = In(e, {L".pdf", L".doc", L".rtf", L".odt", L".txt"});
    return toPdf || toDocx || toJpg;
}

void ConvertAsync(HWND hwnd, UINT msg, const std::wstring& path, ConvTarget to, bool toShelf) {
    std::thread([=] {
        std::wstring err, out;
        const bool coInit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        const std::wstring e = Ext(path);
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) err = L"File not found";
        else if (to == ConvTarget::Docx) {
            out = OutPath(path, L".docx");
            err = Word(path, out, 16);  // wdFormatDocumentDefault
        } else if (to == ConvTarget::Pdf) {
            out = OutPath(path, L".pdf");
            if (In(e, {L".xls", L".xlsx", L".csv"})) err = Excel(path, out);
            else if (In(e, {L".ppt", L".pptx"})) err = PowerPoint(path, out);
            else err = Word(path, out, 17);  // wdFormatPDF
        } else if (to == ConvTarget::Jpg) {
            out = OutPath(path, L".jpg");
            if (In(e, {L".png", L".bmp", L".gif", L".tif", L".tiff", L".heic", L".heif", L".webp"})) err = PictureToJpg(path, nullptr, 0, out);
            else if (e == L".pdf") err = PdfFirstPageToJpg(path, out);
            else {  // an Office file: first page through a temporary PDF
                wchar_t tmp[MAX_PATH]{};
                GetTempPathW(MAX_PATH, tmp);
                const std::wstring pdf = std::wstring(tmp) + L"mydock_conv_" + std::to_wstring(GetTickCount64()) + L".pdf";
                if (In(e, {L".xls", L".xlsx"})) err = Excel(path, pdf);
                else if (In(e, {L".ppt", L".pptx"})) err = PowerPoint(path, pdf);
                else err = Word(path, pdf, 17);
                if (err.empty()) err = PdfFirstPageToJpg(pdf, out);
                DeleteFileW(pdf.c_str());
            }
        } else err = L"Nothing to convert to";
        if (err.empty() && GetFileAttributesW(out.c_str()) == INVALID_FILE_ATTRIBUTES) err = L"The result was not created";
        PostMessageW(hwnd, msg, (err.empty() ? 1 : 0) | (toShelf ? 2 : 0), (LPARAM) new std::wstring(err.empty() ? out : err));
        if (coInit) CoUninitialize();
    }).detach();
}

}  // namespace mydock
