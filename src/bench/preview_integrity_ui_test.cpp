#include "../ui/archive_preview.h"
#include "../ui/table_view.h"
#include "../ui/preview_notice.h"
#include "../ui/ui_compositor.h"
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <string_view>
#include <vector>

template <typename T> using WrlPtr = Microsoft::WRL::ComPtr<T>;
namespace {
int failures = 0;
void Check(bool ok, const char* label) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
bool SavePng(ID2D1DeviceContext* dc, ID2D1Bitmap1* bitmap, const std::filesystem::path& path) {
    WrlPtr<ID2D1Bitmap1> readable;
    auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, bitmap->GetPixelFormat());
    const auto size = bitmap->GetPixelSize();
    if (FAILED(dc->CreateBitmap(size, nullptr, 0, props, &readable)) || FAILED(readable->CopyFromBitmap(nullptr, bitmap, nullptr))) return false;
    D2D1_MAPPED_RECT mapped{};
    if (FAILED(readable->Map(D2D1_MAP_OPTIONS_READ, &mapped))) return false;
    WrlPtr<IWICImagingFactory> wic;
    WrlPtr<IWICStream> stream;
    WrlPtr<IWICBitmapEncoder> encoder;
    WrlPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    const bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
        SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(size.width, size.height)) &&
        SUCCEEDED(frame->SetPixelFormat(&format)) && SUCCEEDED(frame->WritePixels(size.height, mapped.pitch, mapped.pitch * size.height, mapped.bits)) &&
        SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
    readable->Unmap();
    return ok;
}
bool GuardUnchanged(ID2D1DeviceContext* dc, ID2D1Bitmap1* bitmap, const D2D1_RECT_F& rect) {
    WrlPtr<ID2D1Bitmap1> readable;
    const auto size = bitmap->GetPixelSize();
    auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, bitmap->GetPixelFormat());
    if (FAILED(dc->CreateBitmap(size, nullptr, 0, props, &readable)) || FAILED(readable->CopyFromBitmap(nullptr, bitmap, nullptr))) return false;
    D2D1_MAPPED_RECT map{};
    if (FAILED(readable->Map(D2D1_MAP_OPTIONS_READ, &map))) return false;
    bool ok = true;
    for (UINT y=0; y<size.height && ok; ++y) for (UINT x=0; x<size.width; ++x) {
        if (x >= rect.left-1 && x < rect.right+1 && y >= rect.top-1 && y < rect.bottom+1) continue;
        const auto* pixel=map.bits+y*map.pitch+x*4;
        if (pixel[0]!=255 || pixel[1]!=0 || pixel[2]!=255) { ok=false; break; }
    }
    readable->Unmap();
    return ok;
}
std::wstring Workbook(size_t selected = 0, bool failed = false) {
    std::wstring p=L"PULSETBL\t1\nW\t100\t" + std::wstring(failed ? L"0" : L"1") + L"\t"+std::to_wstring(selected)+L"\n";
    for (size_t i=0;i<100;++i) {
        p += L"S\txlsx\tSheet"+std::to_wstring(i+1);
        if (i==selected && failed) p += L"\t0\t0\t1\tread-failed\t0\n";
        else if (i==selected) p += L"\t1\t1\t0\t\t0\nR\tvalue"+std::to_wstring(i+1)+L"\n";
        else p += L"\t0\t0\t0\tnot-loaded\t0\n";
    }
    return p;
}

void RunArchiveSelection(pulse::ui::Compositor& compositor, ID2D1Bitmap1* bitmap,
                         D2D1_RECT_F rect, const pulse::ui::Theme& theme, D2D1_COLOR_F bg,
                         float scale, const std::wstring& tag) {
    using pulse::ui::ArchivePreview;
    auto* dc = compositor.Dc();
    ArchivePreview archive;
    const std::wstring files =
        L"0\t-\t1\t-\t-\talpha.txt\n0\t-\t2\t-\t-\tbravo.txt\n"
        L"0\t-\t3\t-\t-\tcharlie.txt\n0\t-\t4\t-\t-\tdelta.txt\n";
    Check(archive.SetPayload(L"PULSEARC\t1\tDIR\t-\t2\n" + files, L"Sample folder", 10), "parse quick folder listing");
    archive.SetGridMode(false);
    archive.SetSort(ArchivePreview::SortKey::Name, false);
    const auto draw = [&] {
        dc->BeginDraw();
        dc->Clear(bg);
        archive.Draw(dc, &compositor, rect, theme, scale, true);
        Check(SUCCEEDED(dc->EndDraw()), "draw selection in the production control");
    };
    const auto point_for = [&](const wchar_t* path, bool grid = false) -> D2D1_POINT_2F {
        const float start = rect.left + (grid ? 4.0f : 32.0f) * scale;
        const float end = grid ? rect.right : start + scale;
        for (float y = rect.top; y < rect.bottom; y += scale)
            for (float x = start; x < end; x += 4.0f * scale)
                if (archive.SelectAt(x, y) && archive.SelectedPath() == path)
                    return {x + (grid ? 8.0f * scale : 0.0f), y + 8.0f * scale};
        return {};
    };
    const auto click = [&](D2D1_POINT_2F point, bool ctrl = false, bool shift = false) {
        return archive.Click(point.x, point.y, ctrl, shift, true) && archive.Release(point.x, point.y);
    };
    const auto selected = [&] {
        std::vector<std::wstring> paths;
        for (const auto& entry : archive.SelectedEntries()) paths.push_back(entry.path);
        return paths;
    };
    draw();
    const auto alpha = point_for(L"alpha.txt"), bravo = point_for(L"bravo.txt");
    const auto charlie = point_for(L"charlie.txt"), delta = point_for(L"delta.txt");
    Check(click(alpha) && click(charlie, true) &&
          selected() == std::vector<std::wstring>{L"alpha.txt", L"charlie.txt"}, "Ctrl selects disjoint rows");
    Check(archive.SelectAt(alpha.x, alpha.y) && archive.SelectionCount() == 2,
          "right-click on a selected row retains the group");
    Check(click(charlie, true) && archive.SelectedPath() == L"alpha.txt", "Ctrl toggles an individual row off");
    Check(click(alpha) && click(delta, false, true) && archive.SelectionCount() == 4 &&
          click(charlie, false, true) && archive.SelectionCount() == 3, "Shift extends and shrinks around the anchor");

    const float gutter = rect.left + 8.0f * scale;
    const auto move_box = [&](D2D1_POINT_2F to) { return archive.MoveMarquee(to.x, to.y, 4.0f * scale, 4.0f * scale); };
    Check(archive.Click(gutter, bravo.y, false, false, true) && move_box(delta) && archive.MarqueeActive() &&
          selected() == std::vector<std::wstring>{L"bravo.txt", L"charlie.txt", L"delta.txt"}, "list marquee replaces the entire selection");
    draw();
    const auto save = [&](const wchar_t* mode) {
        const auto path = std::filesystem::path(L"build/preview-integrity-ui") / (std::wstring(mode) + L"-" + tag + L".png");
        Check(SavePng(dc, bitmap, path), "save selection screenshot");
    };
    save(L"folder-list-marquee");
    archive.CancelPress();
    Check(selected() == std::vector<std::wstring>{L"alpha.txt", L"bravo.txt", L"charlie.txt"}, "cancel restores the prior group");
    Check(archive.Click(gutter, bravo.y, true, false, true) && move_box(delta) &&
          archive.Release(delta.x, delta.y) && selected() == std::vector<std::wstring>{L"alpha.txt", L"delta.txt"},
          "Ctrl marquee toggles against the original group");
    Check(archive.SetPayload(L"PULSEARC\t1\tDIR\t-\t0\n0\t-\t8\t-\t-\t00.txt\n" + files, L"Sample folder", 18) &&
          selected() == std::vector<std::wstring>{L"alpha.txt", L"delta.txt"}, "full count preserves selection by path despite changed indices");
    Check(archive.SetSort(ArchivePreview::SortKey::Name, true) &&
          selected() == std::vector<std::wstring>{L"delta.txt", L"alpha.txt"}, "sort preserves the group by item identity");

    Check(archive.SetPayload(L"PULSEARC\t1\tzip\t-\t0\n" + files, L"Archive.zip", 12), "parse archive fixture");
    archive.SetSort(ArchivePreview::SortKey::Name, false);
    archive.SetGridMode(true);
    draw();
    const auto tile_a = point_for(L"alpha.txt", true), tile_b = point_for(L"bravo.txt", true);
    const D2D1_POINT_2F box_end{tile_b.x, tile_b.y + 60.0f * scale};
    Check(tile_a.x < tile_b.x && tile_a.y == tile_b.y &&
          archive.Click(tile_a.x, tile_a.y, false, true, true) && move_box(box_end) &&
          selected() == std::vector<std::wstring>{L"alpha.txt", L"bravo.txt"}, "thumbnail marquee intersects both tiles on its row");
    draw();
    save(L"archive-grid-marquee");
    Check(archive.Release(box_end.x, box_end.y) && !archive.MarqueeActive() &&
          archive.Click(tile_a.x, tile_a.y, false, false, true) && archive.DragOutPending() && archive.SelectionCount() == 2,
          "press on a selected archive tile arms drag-out with the full group");
    archive.CancelPress();
    archive.SetGridMode(false);

    std::wstring long_listing = L"PULSEARC\t1\tDIR\t-\t0\n";
    for (int i = 100; i < 160; ++i)
        long_listing += L"0\t-\t1\t-\t-\tfile" + std::to_wstring(i) + L".txt\n";
    Check(archive.SetPayload(long_listing, L"Scrollable folder", 60), "parse scrollable folder fixture");
    draw();
    const auto top = point_for(L"file100.txt");
    const D2D1_POINT_2F outside{top.x, rect.bottom + 120.0f * scale};
    Check(archive.Click(gutter, top.y, false, false, true) && move_box(outside), "marquee tracks a captured pointer beyond the viewport");
    for (int i = 0; i < 80 && archive.ScrollMarquee(); ++i) {}
    Check(archive.Release(outside.x, outside.y) && archive.SelectionCount() == 60,
          "edge scrolling extends the selection while retaining offscreen rows");
}

void Run(pulse::ui::Compositor& compositor, bool dark, float scale, const wchar_t* language, bool selection_only) {
    using namespace pulse::ui;
    auto* dc=compositor.Dc();
    auto* factory=compositor.DwriteFactory();
    const auto theme=MakeTheme(dark,HexColor(0x0078d4));
    const auto bg=dark ? HexColor(0x202020) : HexColor(0xffffff);
    const float width=380*scale, height=560*scale;
    const auto rect=D2D1::RectF(12*scale,12*scale,width-12*scale,height-12*scale);
    WrlPtr<ID2D1Bitmap1> bitmap;
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
    Check(SUCCEEDED(dc->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(width),static_cast<UINT32>(height)),nullptr,0,props,&bitmap)),"create offscreen bitmap");
    if (!bitmap) return;
    dc->SetTarget(bitmap.Get()); dc->SetDpi(96,96);
    const std::wstring tag=std::wstring(language)+L"-"+(dark ? L"dark-" : L"light-")+std::to_wstring(static_cast<int>(scale*100));
    if (selection_only) {
        RunArchiveSelection(compositor, bitmap.Get(), rect, theme, bg, scale, tag);
        dc->SetTarget(nullptr);
        return;
    }
    auto save=[&](const wchar_t* name) { Check(SavePng(dc,bitmap.Get(),std::filesystem::path(L"build/preview-integrity-ui")/(std::wstring(name)+L"-"+tag+L".png")),"save screenshot"); };
    ArchivePreview archive;
    Check(archive.SetPayload(L"PULSEARC\t1\tDIR\t-\t1\n0\td\t14\t-\t-\tfolder\n1\t-\t14\t-\t-\tnested.txt\n0\t-\t10\t-\t-\tsecond.txt\n",L"Sample folder",24),"parse folder fixture");
    auto drawArchive=[&] { dc->BeginDraw();dc->Clear(bg);archive.Draw(dc,&compositor,rect,theme,scale,true);Check(SUCCEEDED(dc->EndDraw()),"draw real archive control"); };
    drawArchive();
    auto pointFor=[&](const wchar_t* path) {
        for (float y=rect.top;y<rect.bottom;y+=scale) if (archive.SelectAt(rect.left+30*scale,y) && archive.SelectedPath()==path) return y;
        return -1.0f;
    };
    const float second=pointFor(L"second.txt");
    Check(second>=0 && !archive.SelectedIsDirectory(),"right-click selects second file row");
    const float folder=pointFor(L"folder");
    Check(folder>=0 && archive.SelectedIsDirectory(),"right-click selects directory row");
    archive.Key(VK_RIGHT); drawArchive();
    const float nested=pointFor(L"folder\\nested.txt");
    Check(nested>=0 && !archive.SelectedIsDirectory(),"right-click selects nested file row");
    Check(archive.SelectAt(rect.left+30*scale,folder) && archive.SelectedIsDirectory(),"right-click directory does not toggle expansion");
    Check(archive.SelectAt(rect.left+30*scale,nested) && archive.SelectedPath()==L"folder\\nested.txt","nested row remains visible after directory right-click");
    drawArchive();save(L"folder-selected-nested");
    Check(!archive.SelectAt(rect.left+30*scale,rect.bottom-scale) && !archive.HasSelection() && archive.SelectedPath().empty(),"blank space clears prior context target");
    archive.SetPayload(L"PULSEARC\t1\tISO/UDF\t-\t1\n0\t-\t14\t-\t-\tloaded.txt\n",L"Hybrid.iso",50000);
    archive.SetFilter(L"missing");
    Check(archive.FilterHits()==0 && archive.StateNote().find(pulse::l10n::IsChinese() ? L"已加载" : L"loaded")!=std::wstring::npos && archive.StateNote().find(L"UDF")!=std::wstring::npos,"empty search retains loaded-only UDF warning");
    drawArchive();save(L"archive-partial-search");
    TableView table;
    Check(table.SetPayload(Workbook()) && table.PlainText()==L"value1\n","parse on-demand workbook with only selected content");
    auto drawTable=[&] {dc->BeginDraw();dc->Clear(bg);table.Draw(dc,factory,rect,theme,dark,scale,bg,{});Check(SUCCEEDED(dc->EndDraw()),"draw real table control");};
    drawTable();
    bool changed=true;
    for(int i=0;i<16;++i) changed=table.Key(VK_NEXT,false,true)&&changed;
    uint32_t requested=0;
    Check(changed && table.PlainText().empty() && table.SelectedSheetIndex()==16 && table.IsSheetRequestPending(),"Ctrl+PageDown selects unloaded sheet 17 and displays loading state");
    Check(table.TakePendingSheetRequest(requested) && requested==16 && !table.TakePendingSheetRequest(requested),"rapid switches coalesce into exactly one pending sheet request");
    Check(table.SetPayload(Workbook(15)) && table.SelectedSheetIndex()==16 && table.PlainText().empty(),"late response for another sheet cannot replace current selection");
    table.FailPendingSheetRequest(15);
    Check(table.IsSheetRequestPending(),"stale failure cannot cancel current sheet request");
    drawTable();save(L"sheet17-loading");
    Check(table.SetPayload(Workbook(16)) && table.PlainText()==L"value17\n" && !table.IsSheetRequestPending(),"requested sheet 17 response provides its real content");
    drawTable();save(L"sheet17-keyboard");
    Check(table.Key(VK_PRIOR,false,true) && table.PlainText().empty() && table.TakePendingSheetRequest(requested) && requested==15,"previous key requests sheet16 on demand");
    drawTable();
    Check(table.MouseDown(rect.left+43*scale,rect.bottom-17*scale,false) && table.PlainText()==L"value17\n" &&
        !table.IsSheetRequestPending() && !table.TakePendingSheetRequest(requested),"returning to cached sheet17 cancels pending selection without duplicate request");
    table.MouseUp();drawTable();save(L"sheet17-click");
    Check(table.MouseDown(rect.left+75*scale,rect.bottom-17*scale,false) && !table.TakePendingSheetRequest(requested),"clicking selected loaded tab does not queue another request");
    table.MouseUp();
    Check(table.SetPayload(Workbook(15)) && table.SelectedSheetIndex()==16 && table.PlainText()==L"value17\n","cancelled sheet response cannot replace cached current sheet");
    for(size_t i=17;i<100;++i) table.Key(VK_NEXT,false,true);
    Check(table.TakePendingSheetRequest(requested) && requested==99 && table.SetPayload(Workbook(99)) &&
        table.PlainText()==L"value100\n","sheet100 remains selectable and accepts requested content");
    Check(table.Key(VK_PRIOR,false,true) && table.TakePendingSheetRequest(requested) && requested==98,"select another sheet before simulating load failure");
    table.FailPendingSheetRequest(98);
    Check(!table.IsSheetRequestPending() && table.SelectedSheetIndex()==98 && table.PlainText().empty(),"selected-sheet failure retains selection and ends loading");
    drawTable();save(L"sheet-load-failed");
    Check(table.SetPayload(Workbook(98,true)) && table.Key(VK_NEXT,false,true) && table.Key(VK_PRIOR,false,true) &&
        table.TakePendingSheetRequest(requested) && requested==98 && table.SetPayload(Workbook(98,true)) &&
        !table.IsSheetRequestPending(),"identical failed retry response ends loading instead of leaving it pending");
    table.Clear();
    Check(!table.IsSheetRequestPending() && !table.TakePendingSheetRequest(requested) && table.SetPayload(Workbook()) &&
        table.PlainText()==L"value1\n","file change clears pending sheet requests and cached contents");
    table.Clear();
    Check(table.SetPayload(L"PULSETBL\t1\nS\tcsv\tdata.csv\t2\t2\t0\tcomma\t1\nR\ta\tb\nR\t1\t2\nX\ta,b\\n1,2\\n\n") &&
        !table.IsSpreadsheet() && table.PlainText()==L"a\tb\n1\t2\n" && !table.TakePendingSheetRequest(requested),
        "CSV rows and source mode remain independent of spreadsheet loading state");
    WrlPtr<IDWriteTextFormat> format;
    factory->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,13*scale,L"en-US",&format);
    Check(format!=nullptr,"create notice text format");
    if (!format) return;
    for (const auto* error : {L"svg-unsupported:text", L"image-preview-incomplete:frame-limit", L"docx-reading"}) {
        const bool apng = error[0] == L'i';
        const auto text=PreviewNotice(error, apng ? L"PULSEIMG\t1\nT\tanimation\nF\t4096\t4097\n" : L"");
        if (apng) Check(text.find(L"4096 / 4097") != std::wstring::npos,
                        "APNG notice includes actual loaded and declared frame counts");
        const auto notice=D2D1::RectF(24*scale,24*scale,240*scale,240*scale);
        const float wide=DrawPreviewNotice(nullptr,factory,format.Get(),text,D2D1::RectF(0,0,1000*scale,400*scale),scale,theme.text,bg);
        dc->BeginDraw();dc->Clear(HexColor(0xff00ff));
        const float narrow=DrawPreviewNotice(dc,factory,format.Get(),text,notice,scale,theme.text,bg);
        Check(SUCCEEDED(dc->EndDraw()),"render notice");
        Check(narrow>wide && narrow<=notice.bottom-notice.top,"notice wraps within narrow bounds");
        Check(GuardUnchanged(dc,bitmap.Get(),notice),"notice leaves outside guard pixels unchanged");
        save(error[0]==L's' ? L"svg-notice" : apng ? L"apng-notice" : L"docx-notice");
        const auto short_rect=D2D1::RectF(24*scale,24*scale,240*scale,50*scale);
        dc->BeginDraw();dc->Clear(HexColor(0xff00ff));
        const float clipped=DrawPreviewNotice(dc,factory,format.Get(),text,short_rect,scale,theme.text,bg);
        Check(SUCCEEDED(dc->EndDraw()),"render notice in limited height");
        Check(clipped<=short_rect.bottom-short_rect.top && GuardUnchanged(dc,bitmap.Get(),short_rect),"notice respects short available rectangle");
    }
    dc->SetTarget(nullptr);
}
}
int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    pulse::l10n::Initialize(GetModuleHandleW(nullptr),L"en-US");
    std::filesystem::create_directories(L"build/preview-integrity-ui");
    HWND window=CreateWindowExW(0,L"STATIC",L"Preview integrity render tests",WS_OVERLAPPEDWINDOW,0,0,800,600,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(window!=nullptr,"create hidden compositor window");
    {
        pulse::ui::Compositor compositor;
        const bool initialized=window && compositor.Init(window);
        Check(initialized,"initialize production compositor");
        if(initialized) for(const auto* language : {L"en-US", L"zh-CN"}) {
            pulse::l10n::SetLanguage(language);
            Check(!pulse::l10n::Get(pulse::l10n::StringId::ArcFiles).empty() &&
                  !pulse::l10n::Get(pulse::l10n::StringId::ArcFolders).empty(), "localized archive labels are loaded");
            const bool selection_only = argc == 2 && std::wstring_view(argv[1]) == L"--archive-selection";
            for(bool dark : {false,true}) for(float scale : {1.0f,1.5f}) Run(compositor,dark,scale,language,selection_only);
        }
    }
    if(window) DestroyWindow(window);
    CoUninitialize();
    return failures ? 1 : 0;
}
