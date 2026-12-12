#pragma once
// File conversion through the Microsoft Office that is installed on this PC (nothing is bundled):
// Word / text / rich text -> PDF, Excel -> PDF, PowerPoint -> PDF, PDF -> Word (.docx).
#include <windows.h>

#include <cstdint>
#include <string>

namespace mydock {

enum class ConvTarget { None, Pdf, Docx, Jpg };

// What can this file become? Pdf for Office / text files, Docx for a PDF (and Word files that are not .docx yet).
// Jpg for pictures (PNG, BMP, GIF, TIFF, HEIC, WebP), PDFs (first page) and Office files (first page, through a PDF).
bool ConvertOptions(const std::wstring& path, bool& toPdf, bool& toDocx, bool& toJpg);

// Converts on a worker thread. When done posts `msg` to `hwnd`: wParam = 1 ok / 0 failed, lParam = new std::wstring* (the
// output path on success, the reason on failure; the window deletes it). Bit 2 of wParam is `toShelf` handed back.
void ConvertAsync(HWND hwnd, UINT msg, const std::wstring& path, ConvTarget to, bool toShelf = false);

// First page of a PDF as a JPG (PdfImage.cpp, Windows.Data.Pdf). "" on success, else the reason.
std::wstring PdfFirstPageToJpg(const std::wstring& pdf, const std::wstring& outJpg);
// Any picture WIC can read -> JPG (transparent areas become white). From a file, or from bytes when `data` is set.
std::wstring PictureToJpg(const std::wstring& src, const uint8_t* data, size_t n, const std::wstring& outJpg);

}  // namespace mydock
