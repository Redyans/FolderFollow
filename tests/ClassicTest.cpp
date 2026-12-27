#include <windows.h>
#include <commdlg.h>
#include <dlgs.h>
#include <cstdio>
#include <shlobj.h>
#include <wrl/client.h>
#include "../src/Navigation.cpp"
using Microsoft::WRL::ComPtr;

static bool pass, changed, accepted;
static DWORD start;
static WCHAR target[MAX_PATH];
static WCHAR original[] = L"保留 中文 file.fbx";
static HWND getEdit(HWND dlg) {
    HWND holder = GetDlgItem(dlg, cmb13);
    if (!holder) return GetDlgItem(dlg, edt1);
    HWND combo = FindWindowEx(holder, nullptr, L"ComboBox", nullptr);
    return combo ? FindWindowEx(combo,nullptr,L"Edit",nullptr) : nullptr;
}
static BOOL CALLBACK dump(HWND h,LPARAM) {
    WCHAR cls[128]{};GetClassNameW(h,cls,128);
    printf("%p parent=%p id=%d visible=%d class=%ls\n",h,GetParent(h),GetDlgCtrlID(h),IsWindowVisible(h),cls);
    return TRUE;
}
static UINT_PTR CALLBACK onEvent(HWND child, UINT msg, WPARAM, LPARAM l) {
    if(msg!=WM_NOTIFY)return 0;
    HWND dlg=GetParent(child);
    auto code = reinterpret_cast<NMHDR*>(l)->code;
    if(code==CDN_FILEOK){accepted=true;SetWindowLongPtr(child,DWLP_MSGRESULT,1);return TRUE;}
    if(code==CDN_INITDONE) {
        SetTimer(child,1,250,[](HWND childWindow,UINT,UINT_PTR id,DWORD){
            HWND dialog=GetParent(childWindow);
            static int step;
            if(++step==1){
                if(GetEnvironmentVariable(L"FOLDERFOLLOW_DUMP",nullptr,0))EnumChildWindows(dialog,dump,0);
                HWND edit=getEdit(dialog);
                printf("dlg=%p edit=%p\n",dialog,edit);
                if(!edit){PostMessage(dialog,WM_CLOSE,0,0);return;}
                start=GetTickCount();
                std::atomic<LONG> generation{1};
                Transfer task{nullptr,dialog,GetCurrentThreadId(),1,&generation};
                printf("recognized=%d active=%d\n",isFolderDialog(dialog),task.active());
                if (isFolderDialog(dialog)) classicFolder(task,edit,target);
            }
            if(step>=3){
                WCHAR folder[MAX_PATH]{}, filename[MAX_PATH]{};
                SendMessage(dialog,CDM_GETFOLDERPATH,MAX_PATH,(LPARAM)folder);
                GetWindowText(getEdit(dialog),filename,MAX_PATH);
                target[lstrlen(target)-1]=0;
                printf("filter index=%lld ",SendDlgItemMessage(dialog,cmb1,CB_GETCURSEL,0,0));
                pass=changed && !lstrcmpi(folder,target) && !lstrcmp(filename,original) && !accepted;
                printf("path=%d name=%d changed=%d accepted=%d\n",!lstrcmpi(folder,target),!lstrcmp(filename,original),changed,accepted);
                KillTimer(childWindow,id);PostMessage(dialog,WM_CLOSE,0,0);
            }
        });
    }else if(code==CDN_FOLDERCHANGE && start) {
        printf("folder changed in %lu ms\n",GetTickCount()-start);
        changed=true;
    }
    (void)dlg;
    return 0;
}

int wmain(int argc, WCHAR** argv){
    CoInitialize(nullptr);
    WCHAR name[MAX_PATH]{};
    lstrcpy(name,original);
    GetCurrentDirectory(MAX_PATH,target);lstrcat(target,L"\\build\\中文 路径 & 测试#\\");
    CreateDirectory(target,nullptr);
    OPENFILENAME ofn{sizeof(ofn)};
    ofn.lpstrTitle=L"FolderFollow 本地验证";
    ofn.lpstrFile=name;ofn.nMaxFile=MAX_PATH; ofn.lpstrInitialDir=L"C:\\Windows";
    ofn.lpstrFilter=L"FBX\0*.fbx\0All\0*.*\0";
    ofn.lpfnHook=onEvent;
    ofn.Flags=OFN_EXPLORER|OFN_ENABLEHOOK|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_FILEMUSTEXIST;
    if(argc>1&&argv[1][0]==L'm')ofn.Flags|=OFN_ALLOWMULTISELECT;
    BOOL ok=argc>1&&argv[1][0]==L's'?GetSaveFileName(&ofn):GetOpenFileName(&ofn);
    printf("returned=%d result=%s\n",ok,pass&&!ok?"PASS":"FAIL");
    CoUninitialize();return pass&&!ok?0:1;
}
