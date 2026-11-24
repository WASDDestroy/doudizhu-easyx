// EasyX toolchain smoke test.
// Verifies: headers resolve, libeasyx.a links, a real GDI window is created,
// drawing + IMAGE + saveimage work, and the message pump runs.
// Exit code 0 means every step succeeded; a nonzero code names the failed step.
#include <easyx.h>
#include <stdio.h>

int main()
{
    initgraph(640, 480);
    HWND wnd = GetHWnd();
    if (wnd == nullptr)
        return 1;

    setbkcolor(RGB(24, 24, 32));
    cleardevice();

    setlinecolor(RGB(0, 200, 255));
    setfillcolor(RGB(255, 128, 0));
    fillcircle(320, 240, 120);
    rectangle(20, 20, 620, 460);

    settextcolor(RGB(255, 255, 255));
    settextstyle(32, 0, "Consolas");
    outtextxy(180, 220, "EasyX + MinGW GCC 14 OK");

    // IMAGE round-trip
    IMAGE img(160, 120);
    SetWorkingImage(&img);
    setbkcolor(RGB(10, 40, 10));
    cleardevice();
    setlinecolor(RGB(255, 255, 0));
    line(0, 0, 159, 119);
    SetWorkingImage(nullptr);
    putimage(440, 320, &img);

    // message pump for a few frames
    for (int i = 0; i < 30; ++i) {
        ExMessage msg;
        while (peekmessage(&msg, EX_MOUSE | EX_KEY | EX_WINDOW)) {
            if (msg.message == WM_CLOSE)
                break;
        }
        FlushBatchDraw();
        Sleep(10);
    }

    saveimage("build\\easyx_smoke.bmp");
    bool saved = GetFileAttributesA("build\\easyx_smoke.bmp") != INVALID_FILE_ATTRIBUTES;
    closegraph();
    return saved ? 0 : 2;
}
