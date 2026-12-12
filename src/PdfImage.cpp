// PDF -> JPG (first page) with the Windows PDF renderer. C++/WinRT: built with the rest, not syntax-checked outside Visual Studio.
#include "Convert.h"

#include <vector>

#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.UI.h>

namespace mydock {

using namespace winrt;
using namespace Windows::Data::Pdf;
using namespace Windows::Storage;
using namespace Windows::Storage::Streams;

std::wstring PdfFirstPageToJpg(const std::wstring& pdf, const std::wstring& outJpg) {
    try {
        try { init_apartment(apartment_type::multi_threaded); } catch (...) {}
        const StorageFile file = StorageFile::GetFileFromPathAsync(hstring(pdf)).get();
        const PdfDocument doc = PdfDocument::LoadFromFileAsync(file).get();
        if (doc.PageCount() == 0) return L"The PDF has no pages";
        const PdfPage page = doc.GetPage(0);
        const auto size = page.Size();
        PdfPageRenderOptions opt;
        const double scale = 2.0;  // about 150 dpi for a normal page
        opt.DestinationWidth((uint32_t)(size.Width * scale));
        opt.DestinationHeight((uint32_t)(size.Height * scale));
        opt.BackgroundColor(Windows::UI::Color{255, 255, 255, 255});
        InMemoryRandomAccessStream stream;
        page.RenderToStreamAsync(stream, opt).get();
        const uint32_t n = (uint32_t)stream.Size();
        DataReader reader(stream.GetInputStreamAt(0));
        reader.LoadAsync(n).get();
        std::vector<uint8_t> bytes(n);
        reader.ReadBytes(array_view<uint8_t>(bytes.data(), bytes.data() + n));
        return PictureToJpg(L"", bytes.data(), bytes.size(), outJpg);  // the render is a PNG: reuse the picture path
    } catch (...) {
        return L"Windows could not open this PDF (is it password protected?)";
    }
}

}  // namespace mydock
