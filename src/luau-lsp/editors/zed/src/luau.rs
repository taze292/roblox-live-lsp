use serde::Deserialize;
use std::collections::HashMap;
use std::ffi::OsStr;
use std::fs;
use std::path::Path;
use zed::lsp::CompletionKind;
use zed::serde_json::{Map, Value};
use zed::settings::LspSettings;
use zed::{CodeLabel, CodeLabelSpan, LanguageServerId, serde_json};
use zed_extension_api::{self as zed, Result};

mod json;
mod roblox;

const FFLAG_URL: &str =
    "https://clientsettingscdn.roblox.com/v1/settings/application?applicationName=PCDesktopClient";
const FFLAG_PREFIXES: &[&str] = &["FFlag", "FInt", "DFFlag", "DFInt"];
const FFLAG_FILE_NAME: &str = "fflags.json";

#[derive(Debug, Deserialize)]
#[serde(default)]
struct Settings {
    #[serde(rename = "luau-lsp")]
    luau_lsp: serde_json::Map<String, serde_json::Value>,
    roblox: RobloxSettings,
    fflags: FFlagsSettings,
    binary: BinarySettings,
    bridge: BridgeSettings,
    definitions: Vec<String>,
    documentation: Vec<String>,
}

impl Default for Settings {
    fn default() -> Self {
        Settings {
            luau_lsp: Default::default(),
            roblox: Default::default(),
            fflags: Default::default(),
            binary: Default::default(),
            bridge: Default::default(),
            definitions: Default::default(),
            documentation: Default::default(),
        }
    }
}

#[derive(Debug, Deserialize)]
#[serde(default)]
struct RobloxSettings {
    download_api_documentation: bool,
}

impl Default for RobloxSettings {
    fn default() -> Self {
        Self {
            download_api_documentation: true,
        }
    }
}

#[derive(Debug, Deserialize)]
#[serde(default)]
struct FFlagsSettings {
    enable_by_default: bool,
    enable_new_solver: bool,
    sync: bool,
    #[serde(rename = "override")]
    overrides: HashMap<String, String>,
}

impl Default for FFlagsSettings {
    fn default() -> Self {
        Self {
            enable_by_default: false,
            enable_new_solver: false,
            sync: false,
            overrides: Default::default(),
        }
    }
}

#[derive(Debug, Deserialize)]
#[serde(default)]
struct BinarySettings {
    path: Option<String>,
    args: Vec<String>,
}

impl Default for BinarySettings {
    fn default() -> Self {
        Self {
            path: None,
            args: Default::default(),
        }
    }
}

#[derive(Debug, Default, Deserialize)]
#[serde(default)]
struct BridgeSettings {
    path: Option<String>,
    node_path: Option<String>,
}

struct LuauExtension;
fn is_file(path: &str) -> bool {
    fs::metadata(path).map_or(false, |stat| stat.is_file())
}

fn get_extension_settings(settings_val: Option<serde_json::Value>) -> Result<Settings> {
    let mut settings_val = settings_val.unwrap_or_else(|| serde_json::json!({}));

    let Some(settings) = settings_val.as_object_mut() else {
        return Err("invalid luau-lsp settings: `settings` must be an object, but isn't.".into());
    };

    let luau_lsp_settings = settings.remove("luau-lsp");
    let mut value = settings.remove("ext").unwrap_or(settings_val);
    if let Value::Object(o) = &mut value {
        o.insert(
            "luau-lsp".to_string(),
            luau_lsp_settings.unwrap_or(Value::Object(Map::new())),
        );
    }

    let mut result: Result<Settings> =
        serde_path_to_error::deserialize(value).map_err(|e| e.to_string());
    if let Ok(ref mut settings) = result {
        settings
            .luau_lsp
            .entry("platform")
            .or_insert(serde_json::json!({"type": "roblox"}));
        settings
            .luau_lsp
            .entry("remoteTypes")
            .or_insert(serde_json::json!({"enabled": true}));
        let types = json::get_or_insert_object(&mut settings.luau_lsp, "types");
        // Merge luau-lsp.types.definitions and definitions. The former is read by the language
        // server to e.g. not treat definition files as regular luau files. The latter cannot be
        // removed for backwards compatibility reasons.
        let definition_files = json::get_or_insert_array(types, "definitionFiles");
        let old_definition_count = settings.definitions.len();
        for def in &mut *definition_files {
            if let Value::String(s) = def {
                settings.definitions.push(s.clone())
            }
        }
        for i in 0..old_definition_count {
            definition_files.push(Value::String(settings.definitions[i].clone()));
        }
    }
    result
}

fn download_fflags() -> Result<()> {
    zed::download_file(
        FFLAG_URL,
        FFLAG_FILE_NAME,
        zed::DownloadedFileType::Uncompressed,
    )
    .map_err(|e| format!("failed to download file: {e}"))?;
    Ok(())
}

impl zed::Extension for LuauExtension {
    fn new() -> Self {
        Self
    }

    fn language_server_command(
        &mut self,
        language_server_id: &LanguageServerId,
        worktree: &zed::Worktree,
    ) -> Result<zed::Command> {
        let lsp_settings = match LspSettings::for_worktree(language_server_id.as_ref(), worktree) {
            Ok(v) => v,
            Err(e) => return Err(e),
        };

        let settings = get_extension_settings(lsp_settings.settings)?;

        let directory = std::env::current_dir().map_err(|error| error.to_string())?;
        let bundled = directory.join("dist");
        fs::create_dir_all(&bundled).map_err(|e| e.to_string())?;
        for (name, bytes) in [
            (
                "bridge.cjs",
                include_bytes!("../dist/bridge.cjs").as_slice(),
            ),
            (
                "Connect.luau",
                include_bytes!("../dist/Connect.luau").as_slice(),
            ),
            (
                "globalTypes.d.luau",
                include_bytes!("../dist/globalTypes.d.luau").as_slice(),
            ),
        ] {
            let file = bundled.join(name);
            if fs::read(&file).ok().as_deref() != Some(bytes) {
                fs::write(file, bytes).map_err(|e| e.to_string())?;
            }
        }
        let server = settings.binary.path.clone()
            .or_else(|| worktree.which("roblox-live-lsp"))
            .ok_or("Set lsp.luau-lsp.settings.binary.path to the built Roblox Live LSP executable (see the Zed README).")?;
        let bridge = settings
            .bridge
            .path
            .clone()
            .unwrap_or_else(|| bundled.join("bridge.cjs").to_string_lossy().into_owned());
        let node = settings.bridge.node_path.clone().or_else(|| worktree.which("node"))
            .ok_or("Node.js 22 or newer is required; set settings.bridge.node_path if it is not on PATH.")?;

        let current_dir = std::env::current_dir().unwrap();
        let current_dir_str = current_dir.display();

        fn is_path_absolute(path: &str) -> bool {
            let (platform, _) = zed::current_platform();
            match platform {
                // We need to handle Windows manually because of our UNIX-based WASM environment
                zed::Os::Windows => {
                    let mut chars = path.chars();
                    match (chars.next(), chars.next(), chars.next()) {
                        (Some(drive), Some(':'), Some(sep)) => {
                            drive.is_ascii_alphabetic() && (sep == '\\' || sep == '/')
                        }
                        // UNC path
                        _ => path.starts_with("//") || path.starts_with("\\\\"),
                    }
                }
                _ => Path::new(OsStr::new(path)).is_absolute(),
            }
        }

        let mut args = vec![bridge, server];
        args.push("lsp".into());

        // Handle fflag settings.
        {
            if !settings.fflags.enable_by_default {
                args.push("--no-flags-enabled".into());
            }

            let mut fflags = HashMap::new();

            if settings.fflags.sync {
                if !is_file(FFLAG_FILE_NAME) {
                    download_fflags()?;
                }
                let as_str = fs::read_to_string(FFLAG_FILE_NAME)
                    .map_err(|e| format!("failed to read fflags.json: {e}"))?;
                let json: serde_json::Value = serde_json::from_str(&as_str)
                    .map_err(|e| format!("failed to parse fflags.json: {e}"))?;
                let Some(json_map) = json.as_object() else {
                    return Err("failed to sync fflags: error when parsing fetched fflags: fflags must be an object, but isn't.".into());
                };
                let Some(app_settings_val) = json_map.get("applicationSettings") else {
                    return Err("failed to sync fflags: error when reading parsed fflags: json.applicationSettings must exist, but doesn't.".into());
                };
                let Some(app_settings) = app_settings_val.as_object() else {
                    return Err("failed to sync fflags: error when reading parsed fflags: json.applicationSettings must be an object, but isn't.".into());
                };
                for (name, value) in app_settings.iter() {
                    let Some(value) = value.as_str() else {
                        return Err("failed to sync fflags: error when reading parsed fflags: all values in json.applicationSettings must be strings, but one or more aren't.".into());
                    };
                    for prefix in FFLAG_PREFIXES {
                        if name.starts_with(&format!("{prefix}Luau")) {
                            fflags.insert(name[prefix.len()..].into(), value.to_string());
                            break;
                        }
                    }
                }
            }

            for (name, value) in settings.fflags.overrides.iter() {
                if name.len() == 0 || value.len() == 0 {
                    return Err("failed to apply fflag overrides: all overrides must have a non-empty name and value.".into());
                }
                fflags.insert(name.clone(), value.to_string());
            }

            if settings.fflags.enable_new_solver {
                fflags.insert("LuauSolverV2".to_string(), "true".to_string());
                fflags.insert(
                    "LuauNewSolverPopulateTableLocations".to_string(),
                    "true".to_string(),
                );
                fflags.insert(
                    "LuauNewSolverPrePopulateClasses".to_string(),
                    "true".to_string(),
                );
            }

            for (name, value) in fflags.iter() {
                args.push(format!("--flag:{}={}", name, value).into());
            }
        }

        args.push(format!(
            "--definitions:@roblox={}",
            bundled.join("globalTypes.d.luau").display()
        ));
        if settings.roblox.download_api_documentation {
            if !is_file(roblox::API_DOCS_FILE_NAME) {
                roblox::download_api_docs()?;
            }
            args.push(format!(
                "--docs={}/{}",
                &current_dir_str,
                roblox::API_DOCS_FILE_NAME
            ));
        }

        // Handle documentation and definition settings.
        // Happens after handling Roblox settings because we want these to be added after the
        // Roblox definition files are, because otherwise they can't depend on the Roblox types.
        {
            fn get_prefix<'a>(path: &str, proj_root_str: &'a str) -> &'a str {
                match is_path_absolute(path) {
                    true => "",
                    false => proj_root_str,
                }
            }

            let proj_root_str = &format!("{}/", worktree.root_path());

            for def in &settings.definitions {
                let prefix = get_prefix(&def, &proj_root_str);
                args.push(format!("--definitions={prefix}{def}").into());
            }

            for doc in &settings.documentation {
                let prefix = get_prefix(&doc, &proj_root_str);
                args.push(format!("--docs={prefix}{doc}").into());
            }
        }

        for arg in &settings.binary.args {
            args.push(arg.into());
        }

        Ok(zed::Command {
            command: node,
            args,
            env: vec![(
                "ROBLOX_LSP_CONFIG".into(),
                Value::Object(settings.luau_lsp).to_string(),
            )],
        })
    }

    fn language_server_initialization_options(
        &mut self,
        language_server_id: &LanguageServerId,
        worktree: &zed_extension_api::Worktree,
    ) -> Result<Option<serde_json::Value>> {
        let lsp_settings = LspSettings::for_worktree(language_server_id.as_ref(), worktree)?;
        let initialization_options = lsp_settings.initialization_options;
        Ok(initialization_options)
    }

    fn label_for_completion(
        &self,
        _language_server_id: &LanguageServerId,
        completion: zed::lsp::Completion,
    ) -> Option<CodeLabel> {
        match completion.kind? {
            CompletionKind::Method | CompletionKind::Function => {
                let mut code = completion.label.clone();
                if let Some(detail) = completion.label_details.and_then(|ld| ld.detail) {
                    code.push_str(detail.as_str());
                } else {
                    code.push_str("()");
                }
                Some(CodeLabel {
                    spans: vec![CodeLabelSpan::code_range(0..code.len())],
                    filter_range: (0..code.len()).into(),
                    code,
                })
            }
            _ => None,
        }
    }

    fn language_server_workspace_configuration(
        &mut self,
        language_server_id: &zed::LanguageServerId,
        _worktree: &zed::Worktree,
    ) -> Result<Option<serde_json::Value>> {
        let settings_val = LspSettings::for_worktree(language_server_id.as_ref(), _worktree)
            .ok()
            .and_then(|lsp_settings| lsp_settings.settings.clone());
        let settings = get_extension_settings(settings_val)?;
        Ok(Some(serde_json::json!({
            "luau-lsp": settings.luau_lsp
        })))
    }
}

zed::register_extension!(LuauExtension);
