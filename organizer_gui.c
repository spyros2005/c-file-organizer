// organizer_gui.c — File Organizer v2.4 (Win32, Minimal-Modern, Light default)
// Build:
//   windres organizer_gui.rc -O coff -o organizer_gui.res
//   gcc -O2 -Wall -Wextra -mwindows -o organizer_gui.exe organizer_gui.c organizer_gui.res -lcomctl32 -lshell32 -lole32 -ldwmapi -luxtheme

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>


// -------------------- IDs --------------------
#define ID_EDIT_PATH     1001
#define ID_BTN_BROWSE    1002
#define ID_CHK_RECURSE   1003
#define ID_CHK_DRYRUN    1004
#define ID_CHK_BYEXT     1005
#define ID_BTN_START     1006
#define ID_BTN_STOP      1007
#define ID_PROGRESS      1008
#define ID_LIST_LOG      1009
#define ID_STATUS        1010
#define ID_PERCENT       1011

// Menu
#define IDM_FILE_OPEN    2001
#define IDM_FILE_EXPORT  2002
#define IDM_FILE_EXIT    2003
#define IDM_VIEW_LIGHT   2101
#define IDM_VIEW_DARK    2102
#define IDM_HELP_ABOUT   2201

// App messages
#define WM_APP_LOG       (WM_APP + 1)
#define WM_APP_DONE      (WM_APP + 2)
#define WM_APP_STEP      (WM_APP + 3)

#define PATHBUF 4096

// -------------------- Theme --------------------
typedef struct { COLORREF bg, panel, text, accent, listBg, listText, statusBg, statusText; } Theme;
static Theme THEME_LIGHT = { RGB(247,249,253), RGB(255,255,255), RGB(22,26,33), RGB(76,130,251), RGB(255,255,255), RGB(22,26,33), RGB(237,240,247), RGB(48,54,68) };
static Theme THEME_DARK  = { RGB(15,20,27),   RGB(21,28,37),   RGB(233,237,245), RGB(76,130,251), RGB(26,35,48),   RGB(233,237,245), RGB(16,24,35),   RGB(201,211,227) };
static int g_dark = 0; // Light by default

// GDI
static HBRUSH gBrushPanel = NULL, gBrushList = NULL;
static HFONT  gFont = NULL;

// -------------------- Logic data --------------------
typedef struct { const char* category; const char* exts; } Map;
static const Map MAPS[] = {
    {"Images",     "jpg jpeg png gif bmp webp svg tiff heic avif"},
    {"Videos",     "mp4 mkv mov avi wmv webm m4v mpg mpeg 3gp flv"},
    {"Audio",      "mp3 wav flac aac m4a ogg opus wma"},
    {"Documents",  "pdf doc docx xls xlsx ppt pptx txt rtf odt ods odp csv md markdown"},
    {"Archives",   "zip rar 7z tar gz bz2 xz iso"},
    {"Code",       "c h cpp hpp cc java js ts jsx tsx py rb go rs php cs swift kt html css json xml yaml yml sql sh bat ps1"},
    {"Fonts",      "ttf otf woff woff2 eot"},
    {"Installers", "exe msi"},
    {"Other",      ""}
};

typedef struct {
    HWND hwnd;
    HWND hEditPath, hBrowse, hRecurse, hDry, hByExt, hStart, hStop, hProg, hList, hPercent, hStatus;
    char root[PATHBUF];
    int recursive, dryrun, byext;
    volatile int cancel;
    UINT totalFiles, processed;
    char* logbuf; size_t logcap, loglen;
} Ctx;
static Ctx g;

// -------------------- Utils --------------------
static void join_path(char* out, size_t n, const char* a, const char* b){
    if(!a||!*a){ _snprintf(out,n,"%s", b?b:""); return; }
    if(!b||!*b){ _snprintf(out,n,"%s", a); return; }
    size_t la=strlen(a); int need = la>0 && a[la-1]!='\\' && a[la-1]!='/';
    _snprintf(out,n,"%s%s%s", a, need?"\\":"", b);
}
static int is_regular_file(const char* path){ DWORD a=GetFileAttributesA(path); return (a!=INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static int is_dir(const char* path){ DWORD a=GetFileAttributesA(path); return (a!=INVALID_FILE_ATTRIBUTES) && (a & FILE_ATTRIBUTE_DIRECTORY); }
static const char* get_ext(const char* name){ const char* d=strrchr(name,'.'); return (!d||d==name)?"":(d+1); }
static void to_lower(char* s){ for(;*s;++s) *s=(char)tolower((unsigned char)*s); }
static const char* guess_category(const char* extLower){
    if(!extLower || !*extLower) return "Other";
    for(size_t i=0;i<sizeof(MAPS)/sizeof(MAPS[0]);++i){
        const char* p=MAPS[i].exts; const char* st=p;
        while(*st){ while(*st==' ') st++; const char* en=st; while(*en&&*en!=' ') en++;
            size_t len=(size_t)(en-st);
            if(len>0 && _strnicmp(st,extLower,len)==0 && extLower[len]=='\0') return MAPS[i].category;
            st=en;
        }
    }
    return "Other";
}

// -------------------- Logging --------------------
static void log_append(const char* line){
    size_t L=strlen(line);
    if(g.loglen + L + 2 > g.logcap){ g.logcap = (g.logcap? g.logcap*2 : 4096); g.logbuf=(char*)realloc(g.logbuf,g.logcap); }
    memcpy(g.logbuf+g.loglen, line, L); g.loglen+=L; g.logbuf[g.loglen++]='\n'; g.logbuf[g.loglen]=0;
}
static void ui_log_async(const char* fmt, ...){
    char* buf=(char*)malloc(8192); if(!buf) return;
    va_list ap; va_start(ap,fmt); _vsnprintf(buf,8192,fmt,ap); va_end(ap);
    PostMessageA(g.hwnd, WM_APP_LOG, 0, (LPARAM)buf);
}
static void ui_set_status(const char* text){ SendMessageA(g.hStatus, SB_SETTEXTA, 0, (LPARAM)text); }
static void ui_set_percent(void){
    if(g.totalFiles==0){ SetWindowTextA(g.hPercent, ""); return; }
    UINT p = (g.processed>=g.totalFiles)?100:(g.processed*100u/g.totalFiles);
    char buf[32]; _snprintf(buf,sizeof(buf), "%u%%", p); SetWindowTextA(g.hPercent, buf);
}

// -------------------- Settings --------------------
static void get_exe_dir(char* out, size_t n){ char tmp[PATHBUF]; GetModuleFileNameA(NULL,tmp,(DWORD)sizeof(tmp)); char* s=strrchr(tmp,'\\'); if(s)*s=0; lstrcpynA(out,tmp,(int)n); }
static void get_ini_path(char* out, size_t n){ char d[PATHBUF]; get_exe_dir(d,sizeof(d)); join_path(out,n,d,"settings.ini"); }
static void settings_load(void){
    char ini[PATHBUF]; get_ini_path(ini,sizeof(ini)); FILE* f=fopen(ini,"r"); if(!f) return; char line[1024];
    while(fgets(line,sizeof(line),f)){ char* eq=strchr(line,'='); if(!eq) continue; *eq=0; char* k=line; char* v=eq+1; char* nl=strpbrk(v,"\r\n"); if(nl)*nl=0;
        if(strcmp(k,"last_path")==0) lstrcpynA(g.root,v,(int)sizeof(g.root));
        else if(strcmp(k,"recursive")==0) g.recursive=atoi(v);
        else if(strcmp(k,"dryrun")==0)    g.dryrun=atoi(v);
        else if(strcmp(k,"byext")==0)     g.byext=atoi(v);
        else if(strcmp(k,"dark")==0)      g_dark=atoi(v);
    } fclose(f);
}
static void settings_save(void){
    char ini[PATHBUF]; get_ini_path(ini,sizeof(ini)); FILE* f=fopen(ini,"w"); if(!f) return;
    fprintf(f,"last_path=%s\nrecursive=%d\ndryrun=%d\nbyext=%d\ndark=%d\n", g.root, g.recursive, g.dryrun, g.byext, g_dark); fclose(f);
}

// -------------------- Count & Process --------------------
static void count_dir(const char* dir, int recursive){
    char pattern[PATHBUF]; _snprintf(pattern,sizeof(pattern), "%s\\*", dir);
    WIN32_FIND_DATAA fd; HANDLE h=FindFirstFileA(pattern,&fd); if(h==INVALID_HANDLE_VALUE) return;
    do{ if(strcmp(fd.cFileName,".")==0||strcmp(fd.cFileName,"..")==0) continue;
        char full[PATHBUF]; join_path(full,sizeof(full),dir,fd.cFileName);
        if(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY){ if(recursive) count_dir(full,recursive); }
        else { g.totalFiles++; }
    }while(FindNextFileA(h,&fd)); FindClose(h);
}
static void process_file(const char* dir, const char* name){
    char src[PATHBUF]; join_path(src,sizeof(src),dir,name); if(!is_regular_file(src)) return;
    char ext[64]={0}; const char* e=get_ext(name); if(e&&*e){ lstrcpynA(ext,e,(int)sizeof(ext)); to_lower(ext); }
    const char* cat = g.byext? (ext[0]?ext:"noext") : guess_category(ext);
    char target[PATHBUF]; join_path(target,sizeof(target), g.root, cat); if(!is_dir(target)) CreateDirectoryA(target,NULL);
    char dst[PATHBUF]; join_path(dst,sizeof(dst), target, name);
    if(g.dryrun) ui_log_async("[DRY] %s -> %s", src, dst);
    else{
        if(MoveFileExA(src,dst,MOVEFILE_REPLACE_EXISTING|MOVEFILE_COPY_ALLOWED)) ui_log_async("[OK ] %s -> %s", src, dst);
        else ui_log_async("[ERR] move failed: %s", src);
    }
    g.processed++; PostMessage(g.hwnd, WM_APP_STEP, 0, 0);
}
static void walk_dir(const char* dir, int recursive){
    char pattern[PATHBUF]; _snprintf(pattern,sizeof(pattern), "%s\\*", dir);
    WIN32_FIND_DATAA fd; HANDLE h=FindFirstFileA(pattern,&fd); if(h==INVALID_HANDLE_VALUE){ ui_log_async("[ERR] cannot open: %s", dir); return; }
    do{ if(g.cancel){ FindClose(h); return; }
        if(strcmp(fd.cFileName,".")==0||strcmp(fd.cFileName,"..")==0) continue;
        char full[PATHBUF]; join_path(full,sizeof(full),dir,fd.cFileName);
        if(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY){ if(recursive) walk_dir(full,recursive); }
        else process_file(dir, fd.cFileName);
    }while(FindNextFileA(h,&fd)); FindClose(h);
}
static DWORD WINAPI Worker(LPVOID lp){
    (void)lp; g.cancel=0; g.totalFiles=g.processed=0;
    ui_log_async("Organizing: %s", g.root);
    ui_log_async("Mode: %s, %s, %s", g.byext?"by-extension":"by-category", g.recursive?"recursive":"flat", g.dryrun?"dry-run":"apply");
    count_dir(g.root, g.recursive);
    if(g.totalFiles==0){ ui_log_async("[INFO] No files found."); PostMessage(g.hwnd, WM_APP_DONE, 0, 0); return 0; }
    SendMessage(g.hProg, PBM_SETRANGE, 0, MAKELPARAM(0,(int)g.totalFiles));
    SendMessage(g.hProg, PBM_SETPOS, 0, 0); SetWindowTextA(g.hPercent,"0%");
    walk_dir(g.root, g.recursive);
    PostMessage(g.hwnd, WM_APP_DONE, 0, 0); return 0;
}

// -------------------- Modern look helpers --------------------
static HFONT make_segoe_ui(int pt, int weight){
    HDC hdc=GetDC(NULL); int logpx = GetDeviceCaps(hdc, LOGPIXELSY); ReleaseDC(NULL,hdc);
    int h = -MulDiv(pt, logpx, 72);
    return CreateFontA(h,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,0,0,"Segoe UI");
}
static void update_theme_brushes(void){
    if(gBrushPanel) { DeleteObject(gBrushPanel); gBrushPanel=NULL; }
    if(gBrushList)  { DeleteObject(gBrushList);  gBrushList =NULL; }
    Theme* t = g_dark? &THEME_DARK : &THEME_LIGHT;
    gBrushPanel = CreateSolidBrush(t->panel);
    gBrushList  = CreateSolidBrush(t->listBg);
}
static void enable_round_corners_and_dark(HWND hwnd){
    const DWORD DWMWCP_ROUND = 2; // DWMWINDOWCORNERPREFERENCE
    DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &DWMWCP_ROUND, sizeof(DWORD));
    if(g_dark){ BOOL useDark=TRUE; DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &useDark, sizeof(useDark)); }
}
static void set_explorer_theme(HWND h){ SetWindowTheme(h, L"Explorer", NULL); }

static void set_menu_checks(HWND hwnd){
    HMENU m = GetMenu(hwnd);
    CheckMenuItem(m, IDM_VIEW_LIGHT, MF_BYCOMMAND | (g_dark?MF_UNCHECKED:MF_CHECKED));
    CheckMenuItem(m, IDM_VIEW_DARK,  MF_BYCOMMAND | (g_dark?MF_CHECKED:MF_UNCHECKED));
}

// -------------------- ListView (log) helpers --------------------
static void logview_setup(HWND hList){
    // one column, no header, double buffered
    ListView_SetExtendedListViewStyle(hList, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT | LVS_EX_BORDERSELECT);
    LVCOLUMNA col = {0}; col.mask = LVCF_WIDTH; col.cx = 1000; // arbitrarily wide, we auto-resize on WM_SIZE
    SendMessageA(hList, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
    ListView_SetBkColor(hList, GetSysColor(COLOR_WINDOW));
    ListView_SetTextBkColor(hList, GetSysColor(COLOR_WINDOW));
}
static void logview_add(HWND hList, const char* s){
    LVITEMA it = {0}; it.mask = LVIF_TEXT; it.iItem = ListView_GetItemCount(hList); it.pszText = (LPSTR)s;
    SendMessageA(hList, LVM_INSERTITEMA, 0, (LPARAM)&it);
    ListView_EnsureVisible(hList, it.iItem, FALSE);
}
static void logview_resize(HWND hList, int w){
    SendMessageA(hList, LVM_SETCOLUMNWIDTH, 0, MAKELPARAM(w-8, 0));
}

// -------------------- Dialogs --------------------
static void browse_folder(void){
    BROWSEINFOA bi={0}; bi.hwndOwner=g.hwnd; bi.lpszTitle="Select folder to organize"; bi.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl=SHBrowseForFolderA(&bi);
    if(!pidl) return;
    char path[PATHBUF]={0};
    if (SHGetPathFromIDListA(pidl, path)) SetWindowTextA(g.hEditPath, path);
    CoTaskMemFree(pidl);
}
static void export_log(void){
    char filename[PATHBUF]={0}; OPENFILENAMEA ofn={0};
    ofn.lStructSize=sizeof(ofn); ofn.hwndOwner=g.hwnd; ofn.lpstrFilter="Text Files\0*.txt\0All Files\0*.*\0";
    ofn.lpstrFile=filename; ofn.nMaxFile=(DWORD)sizeof(filename); ofn.lpstrDefExt="txt"; ofn.Flags=OFN_OVERWRITEPROMPT;
    if(GetSaveFileNameA(&ofn)){ FILE* f=fopen(filename,"w"); if(f){ fwrite(g.logbuf?g.logbuf:"",1,g.loglen,f); fclose(f); ui_set_status("Log exported"); } }
}

// -------------------- Window proc --------------------
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam){
    switch(msg){
    case WM_CREATE: {
        DragAcceptFiles(hwnd, TRUE);
        INITCOMMONCONTROLSEX icc={sizeof(icc), ICC_LISTVIEW_CLASSES|ICC_BAR_CLASSES|ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES}; InitCommonControlsEx(&icc);

        // Menu
        HMENU menubar=CreateMenu(); HMENU mFile=CreateMenu(), mView=CreateMenu(), mHelp=CreateMenu();
        AppendMenuA(mFile, MF_STRING, IDM_FILE_OPEN,  "Open Folder...");
        AppendMenuA(mFile, MF_STRING, IDM_FILE_EXPORT,"Export Log...");
        AppendMenuA(mFile, MF_SEPARATOR, 0, NULL);
        AppendMenuA(mFile, MF_STRING, IDM_FILE_EXIT,  "Exit");
        AppendMenuA(mView, MF_STRING, IDM_VIEW_LIGHT, "Theme: Light");
        AppendMenuA(mView, MF_STRING, IDM_VIEW_DARK,  "Theme: Dark");
        AppendMenuA(mHelp, MF_STRING, IDM_HELP_ABOUT, "About");
        AppendMenuA(menubar, MF_POPUP, (UINT_PTR)mFile, "File");
        AppendMenuA(menubar, MF_POPUP, (UINT_PTR)mView, "View");
        AppendMenuA(menubar, MF_POPUP, (UINT_PTR)mHelp, "Help");
        SetMenu(hwnd, menubar);

        // Controls (flat look: χωρίς WS_EX_CLIENTEDGE)
        g.hEditPath = CreateWindowExA(0,"EDIT","",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL, 16, 40, 520, 28, hwnd,(HMENU)ID_EDIT_PATH,NULL,NULL);
        g.hBrowse   = CreateWindowA("BUTTON","Browse...", WS_CHILD|WS_VISIBLE, 548, 40, 100, 28, hwnd,(HMENU)ID_BTN_BROWSE,NULL,NULL);

        g.hRecurse  = CreateWindowA("BUTTON","Recursive",    WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX, 16, 76, 110, 22, hwnd,(HMENU)ID_CHK_RECURSE,NULL,NULL);
        g.hDry      = CreateWindowA("BUTTON","Dry-run",      WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX, 140,76, 90, 22, hwnd,(HMENU)ID_CHK_DRYRUN,NULL,NULL);
        g.hByExt    = CreateWindowA("BUTTON","By extension", WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX, 240,76, 120,22, hwnd,(HMENU)ID_CHK_BYEXT,NULL,NULL);

        g.hStart    = CreateWindowA("BUTTON","Start", WS_CHILD|WS_VISIBLE|BS_DEFPUSHBUTTON, 548, 74, 100, 28, hwnd,(HMENU)ID_BTN_START,NULL,NULL);
        g.hStop     = CreateWindowA("BUTTON","Stop",  WS_CHILD|WS_VISIBLE|WS_DISABLED,      548,106, 100, 28, hwnd,(HMENU)ID_BTN_STOP, NULL,NULL);

        g.hProg     = CreateWindowExA(0, PROGRESS_CLASSA, "", WS_CHILD|WS_VISIBLE|PBS_SMOOTH, 16, 110, 520, 14, hwnd,(HMENU)ID_PROGRESS,NULL,NULL);
        g.hPercent  = CreateWindowA("STATIC","", WS_CHILD|WS_VISIBLE|SS_RIGHT, 548,110,100,14, hwnd,(HMENU)ID_PERCENT,NULL,NULL);

        g.hList     = CreateWindowExA(0, WC_LISTVIEWA, "", WS_CHILD|WS_VISIBLE|LVS_REPORT|LVS_NOCOLUMNHEADER|WS_VSCROLL, 16,136, 632, 330, hwnd,(HMENU)ID_LIST_LOG,NULL,NULL);
        logview_setup(g.hList);

        g.hStatus   = CreateWindowExA(0, STATUSCLASSNAMEA, "", WS_CHILD|WS_VISIBLE|SBARS_SIZEGRIP, 0,0,0,0, hwnd,(HMENU)ID_STATUS,NULL,NULL);
        int parts[2]={400,-1}; SendMessage(g.hStatus, SB_SETPARTS, 2, (LPARAM)parts); ui_set_status("Ready");

        // Modern styling
        gFont = make_segoe_ui(10, FW_NORMAL);
        SendMessage(hwnd, WM_SETFONT, (WPARAM)gFont, TRUE);
        for(HWND c=GetWindow(hwnd, GW_CHILD); c; c=GetWindow(c, GW_HWNDNEXT)) SendMessage(c, WM_SETFONT, (WPARAM)gFont, TRUE);
        update_theme_brushes();
        enable_round_corners_and_dark(hwnd);
        set_explorer_theme(g.hBrowse); set_explorer_theme(g.hStart); set_explorer_theme(g.hStop); set_explorer_theme(g.hList);

        // Load + apply settings
        settings_load(); set_menu_checks(hwnd);
        SetWindowTextA(g.hEditPath, g.root);
        SendMessage(g.hRecurse, BM_SETCHECK, g.recursive?BST_CHECKED:BST_UNCHECKED, 0);
        SendMessage(g.hDry,     BM_SETCHECK, g.dryrun?BST_CHECKED:BST_UNCHECKED, 0);
        SendMessage(g.hByExt,   BM_SETCHECK, g.byext?BST_CHECKED:BST_UNCHECKED, 0);
        break;
    }
    case WM_SIZE: {
        int w=LOWORD(lParam), h=HIWORD(lParam);
        MoveWindow(g.hEditPath,16,40,w-16-116,28,TRUE);
        MoveWindow(g.hBrowse,  w-100-16,40,100,28,TRUE);
        MoveWindow(g.hRecurse, 16,76,110,22,TRUE);
        MoveWindow(g.hDry,     140,76,90,22,TRUE);
        MoveWindow(g.hByExt,   240,76,120,22,TRUE);
        MoveWindow(g.hStart,   w-100-16,74,100,28,TRUE);
        MoveWindow(g.hStop,    w-100-16,106,100,28,TRUE);
        MoveWindow(g.hProg,    16,110,w-16-116,14,TRUE);
        MoveWindow(g.hPercent, w-100-16,110,100,14,TRUE);
        MoveWindow(g.hList,    16,136,w-32,h-136-40,TRUE);
        SendMessage(g.hStatus, WM_SIZE, 0, 0);
        logview_resize(g.hList, w-32);
        break;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORBTN: {
        HDC hdc=(HDC)wParam; Theme* t=g_dark?&THEME_DARK:&THEME_LIGHT;
        SetTextColor(hdc, t->text); SetBkColor(hdc, t->panel);
        return (LRESULT)gBrushPanel;
    }
    case WM_NOTIFY: {
        // future: custom drawing if θέλουμε
        break;
    }
    case WM_COMMAND: {
        switch(LOWORD(wParam)){
        case ID_BTN_BROWSE:
        case IDM_FILE_OPEN: browse_folder(); break;
        case ID_BTN_START: {
            GetWindowTextA(g.hEditPath, g.root, (int)sizeof(g.root));
            g.recursive=(SendMessage(g.hRecurse,BM_GETCHECK,0,0)==BST_CHECKED);
            g.dryrun   =(SendMessage(g.hDry,    BM_GETCHECK,0,0)==BST_CHECKED);
            g.byext    =(SendMessage(g.hByExt,  BM_GETCHECK,0,0)==BST_CHECKED);
            if(!*g.root || !is_dir(g.root)){ MessageBoxA(hwnd,"Please select a valid folder.","File Organizer",MB_ICONWARNING); break; }
            SendMessage(g.hList, LVM_DELETEALLITEMS, 0, 0); g.loglen=0; if(g.logbuf) g.logbuf[0]=0;
            g.cancel=0; g.totalFiles=g.processed=0;
            EnableWindow(g.hStart,FALSE); EnableWindow(g.hStop,TRUE);
            SendMessage(g.hProg, PBM_SETRANGE, 0, MAKELPARAM(0,100)); SendMessage(g.hProg, PBM_SETPOS, 0, 0);
            SetWindowTextA(g.hPercent,""); ui_set_status("Working...");
            CreateThread(NULL,0,Worker,NULL,0,NULL); settings_save(); break;
        }
        case ID_BTN_STOP: g.cancel=1; ui_set_status("Canceling..."); break;
        case IDM_FILE_EXPORT: export_log(); break;
        case IDM_FILE_EXIT: PostQuitMessage(0); break;
        case IDM_VIEW_LIGHT: g_dark=0; set_menu_checks(hwnd); update_theme_brushes(); enable_round_corners_and_dark(hwnd); settings_save(); InvalidateRect(hwnd,NULL,TRUE); break;
        case IDM_VIEW_DARK:  g_dark=1; set_menu_checks(hwnd); update_theme_brushes(); enable_round_corners_and_dark(hwnd); settings_save(); InvalidateRect(hwnd,NULL,TRUE); break;
        case IDM_HELP_ABOUT:
            MessageBoxA(hwnd,
                "File Organizer v2.4 (C, Win32)\n\n"
                "• Minimal-Modern UI (Light/Dark, Segoe UI)\n"
                "• Drag & Drop, Export Log, Progress %\n"
                "• Recursive / Dry-run / By extension\n",
                "About", MB_OK|MB_ICONINFORMATION); break;
        } break;
    }
    case WM_DROPFILES: {
        HDROP h=(HDROP)wParam; char path[PATHBUF]={0};
        if(DragQueryFileA(h,0,path,(UINT)sizeof(path)) && is_dir(path)){
            SetWindowTextA(g.hEditPath, path);
            lstrcpynA(g.root, path, (int)sizeof(g.root)); settings_save();
        }
        DragFinish(h); break;
    }
    case WM_APP_LOG: {
        char* s=(char*)lParam; if(s){ log_append(s); logview_add(g.hList, s); free(s); }
        break;
    }
    case WM_APP_STEP: {
        if(g.totalFiles){ SendMessage(g.hProg, PBM_SETPOS, (WPARAM)g.processed, 0); ui_set_percent(); }
        break;
    }
    case WM_APP_DONE: {
        EnableWindow(g.hStart,TRUE); EnableWindow(g.hStop,FALSE);
        ui_log_async(g.cancel? "Canceled. Processed %u / %u" : "Done. Processed %u / %u", g.processed, g.totalFiles);
        ui_set_status(g.cancel? "Canceled" : "Completed"); break;
    }
    case WM_CLOSE: DragAcceptFiles(hwnd,FALSE); DestroyWindow(hwnd); break;
    case WM_DESTROY:
        if(gFont) DeleteObject(gFont);
        if(gBrushPanel) DeleteObject(gBrushPanel);
        if(gBrushList)  DeleteObject(gBrushList);
        if(g.logbuf) free(g.logbuf);
        PostQuitMessage(0); break;
    default: return DefWindowProc(hwnd,msg,wParam,lParam);
    }
    return 0;
}

// -------------------- WinMain --------------------
int APIENTRY WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow){
    (void)hPrev; (void)lpCmd;
    INITCOMMONCONTROLSEX icc={sizeof(icc), ICC_LISTVIEW_CLASSES|ICC_BAR_CLASSES|ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES}; InitCommonControlsEx(&icc);

    const char* cls="FO2WndModern";
    WNDCLASSA wc={0}; wc.lpszClassName=cls; wc.hInstance=hInst; wc.lpfnWndProc=WndProc;
    wc.hCursor=LoadCursor(NULL, IDC_ARROW); wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1); wc.hIcon=LoadIcon(NULL, IDI_APPLICATION);
    RegisterClassA(&wc);

    HWND hwnd=CreateWindowExA(WS_EX_APPWINDOW, cls, "File Organizer - Minimal Modern", WS_OVERLAPPEDWINDOW,
                              CW_USEDEFAULT,CW_USEDEFAULT, 760, 620, NULL,NULL,hInst,NULL);
    ShowWindow(hwnd, nShow); UpdateWindow(hwnd);
    MSG msg; while(GetMessage(&msg,NULL,0,0)){ TranslateMessage(&msg); DispatchMessage(&msg); }
    return (int)msg.wParam;
}
