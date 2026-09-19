use zed_extension_api::{self as zed, Result};

const API_DOCS_URL: &str = "https://luau-lsp.pages.dev/api-docs/en-us.json";
pub const API_DOCS_FILE_NAME: &str = "api-docs.json";

pub fn download_api_docs() -> Result<()> {
    zed::download_file(
        API_DOCS_URL,
        API_DOCS_FILE_NAME,
        zed::DownloadedFileType::Uncompressed,
    )?;
    Ok(())
}
