// 开发用截图工具：抓主屏或指定窗口区域存 BMP，供验证透明窗口合成效果。
// 用法: screenshot.exe <输出路径> [窗口类名]
//   给定窗口类名时只抓该窗口所在矩形（按物理像素），否则抓整个主屏。
#include <windows.h>
#include <cstdio>

static bool saveBmp(const char* path, HDC src, int x, int y, int w, int h) {
  HDC mem = CreateCompatibleDC(src);
  HBITMAP bmp = CreateCompatibleBitmap(src, w, h);
  HGDIOBJ old = SelectObject(mem, bmp);
  BitBlt(mem, 0, 0, w, h, src, x, y, SRCCOPY | CAPTUREBLT);

  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  int stride = w * 4;
  unsigned char* buf = new unsigned char[(size_t)stride * h];
  GetDIBits(mem, bmp, 0, h, buf, &bi, DIB_RGB_COLORS);

  int rowBytes = (w * 3 + 3) & ~3;
  BITMAPFILEHEADER fh = {};
  BITMAPINFOHEADER ih = bi.bmiHeader;
  ih.biBitCount = 24;
  ih.biSizeImage = rowBytes * h;
  fh.bfType = 0x4D42;
  fh.bfOffBits = sizeof(fh) + sizeof(ih);
  fh.bfSize = fh.bfOffBits + ih.biSizeImage;
  FILE* f = fopen(path, "wb");
  bool ok = false;
  if (f) {
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&ih, sizeof(ih), 1, f);
    unsigned char* row = new unsigned char[rowBytes];
    for (int yy = 0; yy < h; ++yy) {
      for (int xx = 0; xx < w; ++xx) {
        unsigned char* p = buf + (size_t)yy * stride + xx * 4;
        row[xx * 3 + 0] = p[0];
        row[xx * 3 + 1] = p[1];
        row[xx * 3 + 2] = p[2];
      }
      fwrite(row, rowBytes, 1, f);
    }
    delete[] row;
    fclose(f);
    ok = true;
  }
  delete[] buf;
  SelectObject(mem, old);
  DeleteObject(bmp);
  DeleteDC(mem);
  return ok;
}

int main(int argc, char** argv) {
  if (argc < 2) {
    printf("用法: screenshot.exe <输出.bmp> [窗口类名]\n");
    return 1;
  }
  SetProcessDPIAware();
  HDC screen = GetDC(nullptr);
  int x = 0, y = 0, w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
  if (argc > 2) {
    wchar_t cls[128] = {};
    MultiByteToWideChar(CP_ACP, 0, argv[2], -1, cls, 128);
    HWND hwnd = FindWindowW(cls, nullptr);
    if (hwnd) {
      RECT r;
      if (GetWindowRect(hwnd, &r)) { x = r.left; y = r.top; w = r.right - r.left; h = r.bottom - r.top; }
    } else {
      printf("找不到窗口类 %s，改抓整个屏幕\n", argv[2]);
    }
  }
  bool ok = saveBmp(argv[1], screen, x, y, w, h);
  ReleaseDC(nullptr, screen);
  printf("%s %dx%d @%d,%d -> %s\n", ok ? "ok" : "失败", w, h, x, y, argv[1]);
  return ok ? 0 : 1;
}
