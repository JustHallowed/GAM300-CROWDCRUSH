// Fill out your copyright notice in the Description page of Project Settings.

#include "FileDialogs.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SWindow.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <commdlg.h>
#include <shobjidl.h>
#include "Windows/HideWindowsPlatformTypes.h"

namespace {
	HWND GetOwnerWindow(const UWorld* World) {
		if (const UGameViewportClient* GameViewport = World ? World->GetGameViewport() : nullptr) {
			const TSharedPtr<SWindow> Window = GameViewport->GetWindow();
			if (Window.IsValid() && Window->GetNativeWindow().IsValid()) {
				return static_cast<HWND>(Window->GetNativeWindow()->GetOSWindowHandle());
			}
		}
		return nullptr;
	}

	/**
	 * Puts the process's working directory back when it goes out of scope: the dialogs can change it (OFN_NOCHANGEDIR
	 * doesn't stop it for Open dialogs). The first call asks for the length, which includes the terminating zero.
	 */
	struct FKeepWorkingDirectory {
		TArray<WCHAR> WorkingDirectory;
		bool bSaved = false;

		FKeepWorkingDirectory() {
			WorkingDirectory.SetNumZeroed(GetCurrentDirectoryW(0, nullptr));
			bSaved = WorkingDirectory.Num() > 0
				&& GetCurrentDirectoryW(WorkingDirectory.Num(), WorkingDirectory.GetData()) == static_cast<DWORD>(WorkingDirectory.Num() - 1);
		}

		~FKeepWorkingDirectory() {
			if (bSaved) {
				SetCurrentDirectoryW(WorkingDirectory.GetData());
			}
		}
	};
}
#endif

bool FileDialogs::OpenFile(const UWorld* World, const TCHAR* Title, const TCHAR* Filter, const FString& StartFolder, FString& OutPath, FString& OutError) {
	OutError.Empty();
#if PLATFORM_WINDOWS
	// Long enough for any path Windows allows, so a long path isn't mistaken for Cancel
	TArray<WCHAR> FileName;
	FileName.SetNumZeroed(32768);
	const FString InitialDir = StartFolder.IsEmpty() ? FString() : FPaths::ConvertRelativePathToFull(StartFolder).Replace(TEXT("/"), TEXT("\\"));

	OPENFILENAMEW Params = {};
	Params.lStructSize = sizeof(Params);
	Params.hwndOwner = GetOwnerWindow(World);
	Params.lpstrFilter = Filter;
	Params.lpstrFile = FileName.GetData();
	Params.nMaxFile = FileName.Num();
	Params.lpstrTitle = Title;
	Params.lpstrInitialDir = InitialDir.IsEmpty() ? nullptr : *InitialDir;
	Params.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;

	bool bPicked;
	{
		FKeepWorkingDirectory KeepWorkingDirectory;
		bPicked = GetOpenFileNameW(&Params) != 0;
	}

	if (!bPicked) {
		// Zero means the user cancelled
		if (const DWORD Error = CommDlgExtendedError()) {
			OutError = FString::Printf(TEXT("Couldn't open the file dialog (error 0x%x)"), Error);
		}
		return false;
	}

	OutPath = FileName.GetData();
	return true;
#else
	return false;
#endif
}

bool FileDialogs::PickFolder(const UWorld* World, const TCHAR* Title, const FString& StartFolder, FString& OutFolder, FString& OutError) {
	OutError.Empty();
#if PLATFORM_WINDOWS
	// The folder picker is a COM object. The game thread may already have COM in another mode (RPC_E_CHANGED_MODE),
	// which is fine to use as it is; only a successful call here is balanced with CoUninitialize.
	const HRESULT InitResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
	ON_SCOPE_EXIT { if (SUCCEEDED(InitResult)) CoUninitialize(); };

	IFileOpenDialog* Dialog = nullptr;
	if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&Dialog)))) {
		OutError = TEXT("Couldn't open the folder dialog");
		return false;
	}
	ON_SCOPE_EXIT { Dialog->Release(); };

	DWORD Options = 0;
	Dialog->GetOptions(&Options);
	Dialog->SetOptions(Options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
	Dialog->SetTitle(Title);

	if (!StartFolder.IsEmpty()) {
		const FString StartPath = FPaths::ConvertRelativePathToFull(StartFolder).Replace(TEXT("/"), TEXT("\\"));
		IShellItem* StartItem = nullptr;
		if (SUCCEEDED(SHCreateItemFromParsingName(*StartPath, nullptr, IID_PPV_ARGS(&StartItem)))) {
			Dialog->SetFolder(StartItem);
			StartItem->Release();
		}
	}

	HRESULT ShowResult;
	{
		FKeepWorkingDirectory KeepWorkingDirectory;
		ShowResult = Dialog->Show(GetOwnerWindow(World));
	}
	if (ShowResult == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
		return false;
	}

	// The first call that fails gives the error code
	IShellItem* Picked = nullptr;
	PWSTR PickedPath = nullptr;
	HRESULT Result = ShowResult;
	if (SUCCEEDED(Result)) {
		Result = Dialog->GetResult(&Picked);
	}
	if (SUCCEEDED(Result)) {
		Result = Picked->GetDisplayName(SIGDN_FILESYSPATH, &PickedPath);
	}
	if (FAILED(Result)) {
		if (Picked) {
			Picked->Release();
		}
		OutError = FString::Printf(TEXT("Couldn't use the folder dialog (error 0x%x)"), static_cast<uint32>(Result));
		return false;
	}

	OutFolder = PickedPath;
	CoTaskMemFree(PickedPath);
	Picked->Release();
	return true;
#else
	return false;
#endif
}
