#include <Windows.h>

#include "Application.h"

// 起動・ゲームループ・終了処理はApplicationとGameクラスへまとめている。
int WINAPI WinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE /*hPrevInstance*/, _In_ LPSTR /*lpCmdLine*/, _In_ int nCmdShow)
{
    Application application;
    // ウィンドウ上部に出る題名。ここを書き換えると、Editorとゲームの両方の題名が変わる。
    application.SetWindowTitle(L"CG2");
    return application.Run(hInstance, nCmdShow);
}
