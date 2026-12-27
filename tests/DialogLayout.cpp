// Read-only compatibility check for #32770 file dialogs. No paths or filenames recorded.
#include <windows.h>
#include <cstdio>
static BOOL CALLBACK listControl(HWND window, LPARAM) {
    if (IsWindowVisible(window)) {
        WCHAR cls[128]{},parent[128]{};
        HWND holder=GetParent(window);
        GetClassNameW(window,cls,128);
        GetClassNameW(holder,parent,128);
        printf("%ls:%d / %ls:%d\n",parent,GetDlgCtrlID(holder),cls,GetDlgCtrlID(window));
    }
    return TRUE;
}
static BOOL CALLBACK describe(HWND hwnd, LPARAM) {
    WCHAR cls[128]{};
    GetClassNameW(hwnd,cls,128);
    if(!IsWindowVisible(hwnd)||lstrcmpW(cls,L"#32770"))return TRUE;
    DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
    HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!p)return TRUE;
    WCHAR name[MAX_PATH]{};
    DWORD size=MAX_PATH;
    BOOL ok=QueryFullProcessImageNameW(p,0,name,&size);
    CloseHandle(p);
    if(ok && size>=11 && !lstrcmpiW(name+size-11,L"\\3dsmax.exe")){
        printf("Max dialog: OK=%d Cancel=%d\n",!!GetDlgItem(hwnd,1),!!GetDlgItem(hwnd,2));
        EnumChildWindows(hwnd,listControl,0);
    }
    return TRUE;
}
int main(){EnumWindows(describe,0);}
