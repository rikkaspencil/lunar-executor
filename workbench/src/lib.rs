//! Local workbench for the executor rebuild.
//!
//! Two loopback TCP roles:
//! - exec client: dials 127.0.0.1:1212 and pushes a length-prefixed Luau script.
//! - console listener: accepts the module's console stream on 127.0.0.1:1213.
//!
//! Nothing in this crate launches Roblox, opens a window or uses the network
//! beyond 127.0.0.1.

pub mod cli;
pub mod console;
pub mod json;
pub mod mcp;
pub mod mock;
pub mod protocol;
