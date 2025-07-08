#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <fstream>
#include <vector>
#include <sstream>
#include <iomanip>
#include <map>
#include <string>
#include <SFML/Graphics.hpp>
#include <SFML/Window.hpp>
#include <SFML/System.hpp>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")


HWND hMainWnd = nullptr;
HWND hTabControl = nullptr;


HWND hOpenDblButton = nullptr;
HWND hExportChunksButton = nullptr;
HWND hDblLogEdit = nullptr;


static HWND hErrorText;
static HWND hTextureList;
static HWND hPreviewArea;
static HWND hExportTextureButton;
static HWND hExportAllButton;

HWND hOpenChkButton = nullptr;
HWND hViewTexturesButton = nullptr;
HWND hChkLogEdit = nullptr;

std::wstring g_dblPath;
std::vector<std::pair<WORD, std::vector<char>>> g_chunks;
std::vector<std::vector<char>> g_chkData;

std::map<WORD, std::wstring> chunkTypes = {
    {0x82, L"DB_TEXTURE_SET"},
    {0x86, L"DB_MERGED_TEXTURE_SET"},
    {0x87, L"DB_ANIMATED_TEXTURE_SET"},
    {0x63, L"DB_TEXTURE_CONTEXT"},
    {0x25, L"DB_AISCRIPT"},
    {0x26, L"DB_ANIMSCRIPT"},
    {0x60, L"DB_INSTANCE"},
    {0x61, L"DB_GROUP"},
    {0x62, L"DB_LOD"},
    {0x22, L"DB_SOMARRAY"},
    {0x23, L"DB_SOMARRAYBONE"},
    {0x20, L"DB_SINGLSOM"},
    {0x21, L"DB_SINGLSOMBONE"},
    {0x67, L"DB_TEXTURE_CONTEXT (Version should be 2)"},
    {0x64, L"DB_PARTICLE_EMITTER (Version should be 4)"},
    {0x65, L"DB_PARTICLE_SOURCE (Version should be 4)"},
    {0x66, L"DB_PARTICLE_EFFECT (Version should be 2)"},
    {0x63, L"DB_EXPANSION_TABLE (Version should be 1)"},
    {0x61, L"DB_GROUP (Version should be 1)"},
    {0x60, L"DB_INSTANCE (Version should be 4)"},
    {0x62, L"DB_LOD (Version should be 1)"},
    {0x23, L"DB_SOMARRAYBONE (Version should be 3)"},
    {0x22, L"DB_SOMARRAY (Version should be 2)"},
    {0x21, L"DB_SINGLSOMBONE (Version should be 3)"},
    {0x20, L"DB_SINGLSOM (Version should be 2)"},
    {0x24, L"DB_COLLISIONSOMARRAY (Version should be 1)"},
    {0x90, L"DB_WORLD_EMITTERS (Version should be 2) (used in XBOX dbl's)"},
    {0x91, L"DB_WORLD_DISTORTIONS (Version should be 1)"},
    {0x89, L"DB_PARTICLE_SURFACE_LIST (Version should be 1)"},
    {0x88, L"DB_PARTICLE_LIST (Version should be 1)"},
    {0x85, L"DB_EFFECT_LIST (Version should be 1)"},
    {0x84, L"DB_EMITTER_LIST (Version should be 1)"},
    {0x84, L"DB_TERRAIN_LIST (Version should be 1)"},
    {0x69, L"DB_VIS_REGIONS (Version should be 1)"},
    {0x68, L"DB_SCENE_TREE (Version should be 1)"}
};


#pragma pack(push,1)
struct ChunkHeader {
    WORD type;
    WORD flags;
    DWORD endOffset;
    WORD version;
    WORD reserved;
};
#pragma pack(pop)

bool IsTextureSetChunk(WORD type) {
    return (type == 0x82 || type == 0x86 || type == 0x87 || type == 0x63);
}

void ParseAllChunks(const std::wstring& path) {
    g_chunks.clear();

    std::ifstream file(path, std::ios::binary);
    if (!file) return;

    file.seekg(0, std::ios::end);
    std::streamoff fileSize = file.tellg();
    file.seekg(0, std::ios::beg);

    std::streamoff pos = 0;

    while (pos + sizeof(ChunkHeader) < fileSize) {
        file.seekg(pos, std::ios::beg);
        ChunkHeader hdr{};
        file.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));

        bool typeValid = (chunkTypes.count(hdr.type) > 0);

        if (hdr.endOffset == 0 || hdr.endOffset > (fileSize - pos)) {
            typeValid = false;
        }

        if (typeValid) {
            std::streamoff chunkStart = pos;
            std::streamoff chunkEnd = chunkStart + hdr.endOffset;

            std::streamoff dataStart = chunkStart + sizeof(ChunkHeader);
            std::streamoff dataSize = chunkEnd - dataStart;

            if (dataStart + dataSize <= fileSize && dataSize >= 0) {
                std::vector<char> data((size_t)dataSize);
                file.seekg(dataStart, std::ios::beg);
                file.read(data.data(), dataSize);

                std::vector<char> fullChunk(sizeof(hdr) + dataSize);
                memcpy(fullChunk.data(), &hdr, sizeof(hdr));
                memcpy(fullChunk.data() + sizeof(hdr), data.data(), dataSize);

                g_chunks.push_back({ hdr.type, fullChunk });

                pos = chunkEnd;
                continue;
            }
        }
        pos++;
    }
}

void UpdateDblLog() {
    std::wstringstream ss;
    if (g_chunks.empty()) {
        ss << L"No DBL opened.\r\n";
    }
    else {
        ss << L"DBL Path: " << g_dblPath << L"\r\n";
        ss << L"Total chunks: " << g_chunks.size() << L"\r\n\r\n";
        ss << L"Chunks info:\r\n";
        for (int i = 0; i < (int)g_chunks.size(); ++i) {
            WORD type = g_chunks[i].first;
            size_t size = g_chunks[i].second.size();
            ss << L"Chunk #" << (i + 1) << L": ";
            ss << L"Type 0x" << std::hex << std::setw(4) << std::setfill(L'0') << type;
            ss << L" (" << (chunkTypes.count(type) ? chunkTypes[type] : L"Unknown") << L")";
            ss << L", Size: " << std::dec << size << L" bytes\r\n";
        }
    }
    SetWindowText(hDblLogEdit, ss.str().c_str());
}

void ExportChunks(HWND hwnd) {
    if (g_chunks.empty()) {
        MessageBox(hwnd, L"No chunks to export. Open a DBL file first.", L"Error", MB_ICONERROR);
        return;
    }

    wchar_t folderPath[MAX_PATH] = {};
    BROWSEINFO bi = {};
    bi.hwndOwner = hwnd;
    bi.lpszTitle = L"Select folder to export chunks";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;

    LPITEMIDLIST pidl = SHBrowseForFolder(&bi);
    if (!pidl) return;
    SHGetPathFromIDList(pidl, folderPath);
    CoTaskMemFree(pidl);

    std::wstring folder = folderPath;

    for (int i = 0; i < (int)g_chunks.size(); ++i) {
        auto& chunkData = g_chunks[i].second;
        if (chunkData.size() < sizeof(ChunkHeader)) continue;

        std::wstringstream fileNameSS;
        fileNameSS << folder << L"\\Chunk_" << (i + 1) << L".chk";

        std::wstring fileName = fileNameSS.str();

        std::ofstream out(fileName, std::ios::binary);
        if (out) {
            out.write(chunkData.data(), chunkData.size());
            out.close();
        }
    }

    MessageBox(hwnd, L"Chunks exported successfully.", L"Export", MB_ICONINFORMATION);
}

void OpenDBL(HWND hwnd) {
    wchar_t filename[MAX_PATH] = {};
    OPENFILENAME ofn = { sizeof(ofn) };
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"DBL Files\0*.dbl\0All Files\0*.*\0";
    ofn.lpstrFile = filename;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileName(&ofn)) {
        g_dblPath = filename;
        ParseAllChunks(g_dblPath);
        UpdateDblLog();

        ShowWindow(hExportChunksButton, SW_SHOW);
    }
}

void UpdateChkLog() {
    std::wstringstream ss;
    if (g_chkData.empty()) {
        ss << L"No CHK file opened.\r\n";
    }
    else {
        auto& chunk = g_chkData[0];
        size_t size = chunk.size();

        if (size < sizeof(ChunkHeader)) {
            ss << L"CHK data too small for chunk info.\r\n";
        }
        else {
            WORD type = *(WORD*)chunk.data();
            WORD version = *(WORD*)(chunk.data() + 8);

            ss << L"CHK file info:\r\n";
            ss << L"Size: " << size << L" bytes\r\n";
            ss << L"Chunk Type: 0x" << std::hex << std::setw(4) << std::setfill(L'0') << type;
            ss << L" (" << (chunkTypes.count(type) ? chunkTypes[type] : L"Unknown") << L")\r\n";
            ss << L"Version: " << std::dec << version << L"\r\n";
        }
    }
    SetWindowText(hChkLogEdit, ss.str().c_str());
}

void OpenCHK(HWND hwnd) {
    wchar_t filename[MAX_PATH] = {};
    OPENFILENAME ofn = { sizeof(ofn) };
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"CHK Files\0*.chk\0All Files\0*.*\0";
    ofn.lpstrFile = filename;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileName(&ofn)) {
        std::ifstream f(filename, std::ios::binary);
        if (!f) return;
        f.seekg(0, std::ios::end);
        size_t size = (size_t)f.tellg();
        f.seekg(0, std::ios::beg);

        std::vector<char> fileData(size);
        f.read(fileData.data(), size);

        g_chkData.clear();
        g_chkData.push_back(std::move(fileData));

        UpdateChkLog();

        if (!g_chkData.empty() && g_chkData[0].size() >= sizeof(ChunkHeader)) {
            WORD type = *(WORD*)g_chkData[0].data();
            ShowWindow(hViewTexturesButton, IsTextureSetChunk(type) ? SW_SHOW : SW_HIDE);
        }
        else {
            ShowWindow(hViewTexturesButton, SW_HIDE);
        }
    }
}
void ParseTexturesFromChk() {
    SendMessage(hTextureList, LB_RESETCONTENT, 0, 0);

    if (g_chkData.empty()) return;

    const auto& chunk = g_chkData[0];
    std::string raw(chunk.begin(), chunk.end());

    for (size_t pos = 0; pos < raw.size();) {
        if (isprint((unsigned char)raw[pos])) {
            size_t start = pos;
            while (pos < raw.size() && isprint((unsigned char)raw[pos])) ++pos;
            std::string str = raw.substr(start, pos - start);

            if (str.find(".tga") != std::string::npos) {
                size_t lastSlash = str.find_last_of("/\\");
                std::string filenameOnly = (lastSlash != std::string::npos) ? str.substr(lastSlash + 1) : str;

                SendMessageA(hTextureList, LB_ADDSTRING, 0, (LPARAM)filenameOnly.c_str());
            }
        }
        else {
            ++pos;
        }
    }

    EnableWindow(hExportAllButton, SendMessage(hTextureList, LB_GETCOUNT, 0, 0) > 0);
}
sf::Texture texture;
sf::Sprite sprite;

void PreviewTexture(int selectedIndex) {
    WCHAR textureName[MAX_PATH];
    SendMessage(hTextureList, LB_GETTEXT, selectedIndex, (LPARAM)textureName);

    std::wstring texturePath = g_dblPath.substr(0, g_dblPath.find_last_of(L"\\") + 1) + textureName;

    std::string texturePathStr(texturePath.begin(), texturePath.end());

    if (texture.loadFromFile(texturePathStr)) {
        sprite.setTexture(texture);


        sprite.setScale(250.f / texture.getSize().x, 300.f / texture.getSize().y);


        SetWindowText(hPreviewArea, textureName);


        EnableWindow(hExportTextureButton, TRUE);

        SetWindowText(hErrorText, L"Error: None");
    }
    else {
        SetWindowText(hPreviewArea, L"Failed to load texture.");
        std::wstring errorMessage = L"Error: Failed to load texture " + std::wstring(textureName);
        SetWindowText(hErrorText, errorMessage.c_str());
        EnableWindow(hExportTextureButton, FALSE);
    }
}
void LoadTextureFromChunk(const std::vector<char>& chunkData) {
    if (chunkData.size() < sizeof(ChunkHeader)) {
        return;
    }

    std::vector<char> textureData;

    size_t textureStartIndex = sizeof(ChunkHeader);
    size_t textureSize = chunkData.size() - textureStartIndex;

    textureData.assign(chunkData.begin() + textureStartIndex, chunkData.begin() + textureStartIndex + textureSize);

    sf::Texture texture;
    if (texture.loadFromMemory(textureData.data(), textureData.size())) {
        sprite.setTexture(texture);
        sprite.setScale(250.f / texture.getSize().x, 300.f / texture.getSize().y);
    }
    else {
        SetWindowText(hPreviewArea, L"Failed to load texture from chunk.");
        std::wstring errorMessage = L"Error: Failed to load texture from chunk!";
        SetWindowText(hErrorText, errorMessage.c_str());
    }
}

LRESULT CALLBACK TextureViewerWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static sf::RenderWindow* renderWindow = nullptr;
    static bool renderWindowCreated = false;

    switch (msg) {
    case WM_CREATE:
    {
        hTextureList = CreateWindow(L"LISTBOX", nullptr,
            WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY | WS_VSCROLL,
            10, 10, 200, 400, hwnd, (HMENU)1001, nullptr, nullptr);

        hPreviewArea = CreateWindow(L"STATIC", L"Texture Preview Area",
            WS_CHILD | WS_VISIBLE | WS_BORDER | SS_CENTER,
            220, 10, 250, 300, hwnd, (HMENU)1002, nullptr, nullptr);

        hExportTextureButton = CreateWindow(L"BUTTON", L"Export Texture",
            WS_CHILD | WS_VISIBLE | WS_DISABLED,
            220, 320, 120, 30, hwnd, (HMENU)1003, nullptr, nullptr);

        hErrorText = CreateWindow(L"STATIC", L"Error: None",
            WS_CHILD | WS_VISIBLE | WS_BORDER | SS_LEFT,
            220, 360, 250, 30, hwnd, (HMENU)1004, nullptr, nullptr);

        ParseTexturesFromChk();

        if (!renderWindowCreated) {
            HWND hwndPreviewArea = hPreviewArea;
            renderWindow = new sf::RenderWindow(hwndPreviewArea);
            renderWindowCreated = true;
        }

        break;
    }

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case 1001:
        {
            int selectedIndex = (int)SendMessage(hTextureList, LB_GETCURSEL, 0, 0);
            if (selectedIndex != LB_ERR) {
                const auto& chunk = g_chkData[0];
                LoadTextureFromChunk(chunk);
            }
            break;
        }

        case 1003:
            MessageBox(hwnd, L"Export Texture button clicked, but no functionality yet.", L"Export Texture", MB_OK);
            break;
        }
        break;

    case WM_CLOSE:
        EnableWindow(hMainWnd, TRUE);
        DestroyWindow(hwnd);
        break;

    case WM_DESTROY:
        EnableWindow(hExportAllButton, FALSE);
        delete renderWindow;
        break;

    default:
        return DefWindowProc(hwnd, msg, wp, lp);
    }

    if (renderWindow && renderWindow->isOpen()) {
        renderWindow->clear();
        renderWindow->draw(sprite);
        renderWindow->display();
    }

    return 0;
}

void ShowTextureViewer(HWND hwndParent) {
    EnableWindow(hMainWnd, FALSE);

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASS wc = {};
        wc.lpfnWndProc = TextureViewerWndProc;
        wc.hInstance = GetModuleHandle(nullptr);
        wc.lpszClassName = L"TextureViewerWndClass";
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClass(&wc);
        classRegistered = true;
    }

    HWND hwndDlg = CreateWindowEx(
        0,
        L"TextureViewerWndClass",
        L"Texture Viewer",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 640, 480,
        nullptr,
        nullptr,
        GetModuleHandle(nullptr),
        nullptr);

    if (hwndDlg) {
        ShowWindow(hwndDlg, SW_SHOW);
        UpdateWindow(hwndDlg);
    }
}

LRESULT CALLBACK TabWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
    {
        TCITEM tie;
        ZeroMemory(&tie, sizeof(tie));
        tie.mask = TCIF_TEXT;

        hTabControl = CreateWindow(WC_TABCONTROL, nullptr,
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            0, 0, 0, 0, hwnd, nullptr,
            ((LPCREATESTRUCT)lp)->hInstance, nullptr);

        tie.pszText = (LPWSTR)L"DBL";
        TabCtrl_InsertItem(hTabControl, 0, &tie);

        tie.pszText = (LPWSTR)L"CHUNK";
        TabCtrl_InsertItem(hTabControl, 1, &tie);

        hOpenDblButton = CreateWindow(L"BUTTON", L"Open DBL",
            WS_CHILD | WS_VISIBLE,
            10, 10, 120, 30, hwnd, (HMENU)100, nullptr, nullptr);

        hExportChunksButton = CreateWindow(L"BUTTON", L"Export Chunks",
            WS_CHILD | WS_VISIBLE,
            140, 10, 120, 30, hwnd, (HMENU)102, nullptr, nullptr);

        hDblLogEdit = CreateWindow(L"EDIT", nullptr,
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | WS_BORDER,
            10, 50, 480, 360, hwnd, (HMENU)101, nullptr, nullptr);

        hOpenChkButton = CreateWindow(L"BUTTON", L"Open CHK",
            WS_CHILD | WS_VISIBLE,
            10, 10, 120, 30, hwnd, (HMENU)200, nullptr, nullptr);

        hViewTexturesButton = CreateWindow(L"BUTTON", L"View Textures",
            WS_CHILD | WS_VISIBLE,
            140, 10, 120, 30, hwnd, (HMENU)201, nullptr, nullptr);

        hChkLogEdit = CreateWindow(L"EDIT", nullptr,
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | WS_BORDER,
            10, 50, 480, 360, hwnd, (HMENU)202, nullptr, nullptr);

        ShowWindow(hOpenDblButton, SW_SHOW);
        ShowWindow(hExportChunksButton, SW_HIDE);
        ShowWindow(hDblLogEdit, SW_SHOW);

        ShowWindow(hOpenChkButton, SW_HIDE);
        ShowWindow(hChkLogEdit, SW_HIDE);
        ShowWindow(hViewTexturesButton, SW_HIDE);

        break;
    }
    case WM_SIZE:
    {
        RECT rcClient;
        GetClientRect(hwnd, &rcClient);

        SetWindowPos(hTabControl, nullptr, 0, 0, rcClient.right, rcClient.bottom, SWP_NOZORDER);

        int sel = TabCtrl_GetCurSel(hTabControl);

        int yOffset = 35;

        if (sel == 0) {
            MoveWindow(hOpenDblButton, 10, yOffset, 120, 30, TRUE);
            MoveWindow(hExportChunksButton, 140, yOffset, 120, 30, TRUE);
            MoveWindow(hDblLogEdit, 10, yOffset + 40, rcClient.right - 20, rcClient.bottom - yOffset - 50, TRUE);

            ShowWindow(hOpenDblButton, SW_SHOW);
            ShowWindow(hDblLogEdit, SW_SHOW);
            ShowWindow(hExportChunksButton, g_chunks.empty() ? SW_HIDE : SW_SHOW);

            ShowWindow(hOpenChkButton, SW_HIDE);
            ShowWindow(hChkLogEdit, SW_HIDE);
            ShowWindow(hViewTexturesButton, SW_HIDE);
        }
        else if (sel == 1) {
            MoveWindow(hOpenChkButton, 10, yOffset, 120, 30, TRUE);
            MoveWindow(hViewTexturesButton, 140, yOffset, 120, 30, TRUE);
            MoveWindow(hChkLogEdit, 10, yOffset + 40, rcClient.right - 20, rcClient.bottom - yOffset - 50, TRUE);

            ShowWindow(hOpenChkButton, SW_SHOW);
            ShowWindow(hChkLogEdit, SW_SHOW);

            if (!g_chkData.empty() && g_chkData[0].size() >= sizeof(ChunkHeader)) {
                WORD type = *(WORD*)g_chkData[0].data();
                ShowWindow(hViewTexturesButton, IsTextureSetChunk(type) ? SW_SHOW : SW_HIDE);
            }
            else {
                ShowWindow(hViewTexturesButton, SW_HIDE);
            }

            ShowWindow(hOpenDblButton, SW_HIDE);
            ShowWindow(hDblLogEdit, SW_HIDE);
            ShowWindow(hExportChunksButton, SW_HIDE);
        }
        break;
    }
    case WM_NOTIFY:
        if (((LPNMHDR)lp)->hwndFrom == hTabControl && ((LPNMHDR)lp)->code == TCN_SELCHANGE) {
            SendMessage(hwnd, WM_SIZE, 0, 0);
        }
        break;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case 100:
            OpenDBL(hwnd);
            break;
        case 102:
            ExportChunks(hwnd);
            break;
        case 200:
            OpenCHK(hwnd);
            break;
        case 201:
            ShowTextureViewer(hwnd);
            break;
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    default:
        return DefWindowProc(hwnd, msg, wp, lp);
    }
    return 0;
}

int WINAPI wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int nCmdShow) {
    INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_TAB_CLASSES };
    InitCommonControlsEx(&icex);

    WNDCLASS wc1 = {};
    wc1.lpfnWndProc = TabWndProc;
    wc1.hInstance = hInstance;
    wc1.lpszClassName = L"DBLViewerWndClass";
    wc1.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClass(&wc1);

    hMainWnd = CreateWindowEx(0, wc1.lpszClassName, L"DBL Viewer",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 520, 480,
        nullptr, nullptr, hInstance, nullptr);

    ShowWindow(hMainWnd, nCmdShow);
    UpdateWindow(hMainWnd);

    MSG msg = {};
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
