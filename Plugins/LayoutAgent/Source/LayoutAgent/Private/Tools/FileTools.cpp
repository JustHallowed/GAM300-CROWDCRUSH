// save_layout, load_layout, list_layouts, open_project
#include "AgentTools.h"

#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "Misc/Paths.h"
#include "ProjectSystem.h"

using namespace AgentTools;

namespace {
	TSharedRef<FJsonObject> MakeMessage(const FString& Message) {
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("message"), Message);
		return Json;
	}
}

void AgentTools::RegisterFileTools(FMcpServer& Server) {
	AddLayoutTool(Server, TEXT("save_layout"),
		TEXT("Saves the layout. With no name: to the open project or station (File > Save). With a name: as the named layout "
			"of that name, which is a station in the start menu (in the editor, StationLayouts/<name>.json, shared with the team "
			"through git; in the game, the user's own copy). Overwrites a layout of the same name. Refuses to save over the open "
			"project's layout when it couldn't be loaded (list_layouts: open.load_error), unless replace_unreadable is true. Before "
			"saving a new station, call fit_floor so its default 300 x 300 m floor fits the layout (saved with it)."),
		TEXT(R"({"type":"object","properties":{
			"name":{"type":"string","description":"Save as this named layout (station) instead of the open project."},
			"replace_unreadable":{"type":"boolean","description":"Save over the open project's layout even though it couldn't be loaded: it is replaced (the old file, with its models and floorplan, is kept among the backups)."}
		}})"),
		[](UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
			FString Name;
			Args.TryGetStringField(TEXT("name"), Name);
			bool bReplaceUnreadable = false;
			Args.TryGetBoolField(TEXT("replace_unreadable"), bReplaceUnreadable);
			UProjectSystem* Projects = UProjectSystem::Get(&World);

			// The file this save writes
			FString CleanName;
			FString TargetFile;
			if (!Name.IsEmpty()) {
				CleanName = FLayoutSaveLoad::CleanLayoutName(Name);
				if (CleanName.IsEmpty()) {
					Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("'%s' can't be a file name."), *Name)));
					return;
				}
				TargetFile = FLayoutSaveLoad::GetLayoutFilePath(CleanName);
			} else if (Projects && Projects->HasOpenProject()) {
				TargetFile = Projects->GetCurrentLayoutFile();
			} else {
				Done(FLayoutAgentToolResult::Error(TEXT("No project is open: give a name to save it as a named layout.")));
				return;
			}

			// Never over a layout that couldn't be loaded unless the agent says so (replace_unreadable), as every save in the
			// editor refuses. Also covers a named save onto the open station's own file
			FString RefusedMessage;
			if (Projects && !Projects->CanWriteLayoutFile(TargetFile, bReplaceUnreadable, RefusedMessage)) {
				Done(FLayoutAgentToolResult::Error(RefusedMessage + TEXT(" Or pass replace_unreadable: true to replace it (it's kept among the backups).")));
				return;
			}

			FString Message;
			bool bSaved = false;
			if (!CleanName.IsEmpty()) {
				bSaved = FLayoutSaveLoad::Save(Layout, CleanName, Message);
				if (bSaved && Projects) {
					Projects->NoteLayoutFileWritten(TargetFile);
				}
			} else {
				bSaved = Projects->SaveCurrentProject(Layout, Message, bReplaceUnreadable);
			}
			Done(bSaved ? FLayoutAgentToolResult::Ok(MakeMessage(Message)) : FLayoutAgentToolResult::Error(Message));
		});

	AddLayoutTool(Server, TEXT("load_layout"),
		TEXT("Replaces the open layout with a named layout (see list_layouts), e.g. to start from an existing station. Unsaved "
			"changes are lost and the undo history is cleared. The open project stays the same, so save_layout without a name "
			"saves the loaded layout into it."),
		TEXT(R"({"type":"object","required":["name"],"properties":{
			"name":{"type":"string"}
		}})"),
		[](UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
			FString Name;
			if (!Args.TryGetStringField(TEXT("name"), Name)) {
				Done(FLayoutAgentToolResult::Error(TEXT("'name' is required.")));
				return;
			}
			// Loading destroys every placed object
			ReleaseEditorSelection(World);
			FString Message;
			const bool bLoaded = FLayoutSaveLoad::Load(Layout, FLayoutSaveLoad::CleanLayoutName(Name), Message);
			Done(bLoaded ? FLayoutAgentToolResult::Ok(MakeMessage(Message)) : FLayoutAgentToolResult::Error(Message));
		});

	AddTool(Server, TEXT("list_layouts"),
		TEXT("Lists the named layouts (stations), the user's projects, and what is open now (open.load_error: its layout couldn't "
			"be loaded, and save_layout won't save over it)."),
		TEXT(R"({"type":"object","properties":{}})"),
		[](UWorld& World, const FJsonObject& Args, FLayoutAgentToolDone Done) {
			TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetArrayField(TEXT("layouts"), ToJson(FLayoutSaveLoad::FindSavedLayouts()));
			if (const UProjectSystem* Projects = UProjectSystem::Get(&World)) {
				TArray<TSharedPtr<FJsonValue>> ProjectValues;
				for (const FProjectInfo& Project : Projects->GetProjects()) {
					if (Project.IsStation()) {
						continue;	// Listed with the layouts
					}
					TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
					Entry->SetStringField(TEXT("name"), Project.Name);
					Entry->SetStringField(TEXT("project_file"), Project.ProjectFile);
					Entry->SetBoolField(TEXT("missing"), Project.bMissing);
					ProjectValues.Add(MakeShared<FJsonValueObject>(Entry));
				}
				Result->SetArrayField(TEXT("projects"), ProjectValues);
				if (Projects->HasOpenProject()) {
					TSharedRef<FJsonObject> Open = MakeShared<FJsonObject>();
					Open->SetStringField(TEXT("name"), Projects->GetCurrentProjectName());
					Open->SetBoolField(TEXT("station"), Projects->IsCurrentProjectStation());
					Open->SetStringField(TEXT("layout_file"), Projects->GetCurrentLayoutFile());
					// Its layout couldn't be loaded: what's open isn't that layout, and save_layout won't save over it
					if (Projects->IsUnreadableLayoutFile(Projects->GetCurrentLayoutFile())) {
						Open->SetStringField(TEXT("load_error"), Projects->GetUnreadableLayoutReason());
					}
					Result->SetObjectField(TEXT("open"), Open);
				}
			}
			Done(FLayoutAgentToolResult::Ok(Result));
		});

	AddTool(Server, TEXT("open_project"),
		TEXT("Opens a station (station: its name), a project folder (project_file: path of its .ccproj), or creates a new empty "
			"project (new_project: a name) and opens it. Works from the start menu too. The level loads over the next moments: "
			"call get_layout after a few seconds (it fails while loading). Unsaved changes to the open layout are lost. A new project "
			"opens on a 300 x 300 m floor: once its layout is finished, call fit_floor to fit the floor to it."),
		TEXT(R"({"type":"object","properties":{
			"station":{"type":"string"},
			"project_file":{"type":"string"},
			"new_project":{"type":"string"}
		}})"),
		[](UWorld& World, const FJsonObject& Args, FLayoutAgentToolDone Done) {
			UProjectSystem* Projects = UProjectSystem::Get(&World);
			if (!Projects) {
				Done(FLayoutAgentToolResult::Error(TEXT("Projects aren't available here.")));
				return;
			}
			FString Station;
			FString ProjectFile;
			FString NewProject;
			Args.TryGetStringField(TEXT("station"), Station);
			Args.TryGetStringField(TEXT("project_file"), ProjectFile);
			Args.TryGetStringField(TEXT("new_project"), NewProject);
			if (Station.IsEmpty() + ProjectFile.IsEmpty() + NewProject.IsEmpty() != 2) {
				Done(FLayoutAgentToolResult::Error(TEXT("Give exactly one of station, project_file or new_project.")));
				return;
			}

			ReleaseEditorSelection(World);
			FString Error;
			const bool bOpened = !Station.IsEmpty() ? Projects->OpenStation(Station, Error)
				: !ProjectFile.IsEmpty() ? Projects->OpenProjectFile(ProjectFile, Error)
				: Projects->CreateProject(NewProject, Error);
			Done(bOpened ? FLayoutAgentToolResult::Ok(MakeMessage(TEXT("Opening. Call get_layout in a few seconds.")))
				: FLayoutAgentToolResult::Error(Error));
		});
}
