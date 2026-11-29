//! quartz-inject — loads quartz_rs.dll into ModArenaShooter.exe.
//!
//! Usage:
//!   quartz-inject [--dll <path>] [--game <path>] [--launch] [--wait <secs>]
//!                 [--settle <ms>]
//!
//!   --dll <path>     DLL to inject (default: quartz_rs.dll next to this exe)
//!   --game <path>    game exe; used by --launch and to locate the build
//!   --launch, -l     start the game if it isn't already running, then inject
//!   --wait <secs>    how long to wait for the game process (default 30)
//!   --settle <ms>    delay after the process appears, so its D3D12 swapchain is
//!                    up before we inject (default 1500)
//!   --help, -h       this message

use hudhook::inject::Process;
use std::path::PathBuf;
use std::process::Command;
use std::thread::sleep;
use std::time::{Duration, Instant};

const TARGET: &str = "ModArenaShooter.exe";
const DLL: &str = "quartz_rs.dll";

struct Args {
    dll: Option<PathBuf>,
    game: Option<PathBuf>,
    launch: bool,
    wait_secs: u64,
    settle_ms: u64,
}

impl Default for Args {
    fn default() -> Self {
        Args { dll: None, game: None, launch: false, wait_secs: 30, settle_ms: 1500 }
    }
}

fn print_help() {
    println!(
        "quartz-inject — inject {DLL} into {TARGET}\n\n\
         Usage: quartz-inject [--dll <path>] [--game <path>] [--launch] \
         [--wait <secs>] [--settle <ms>]\n\n\
         --dll <path>     DLL to inject (default: {DLL} next to this exe)\n\
         --game <path>    game exe; used by --launch and to locate the build\n\
         --launch, -l     start the game if it isn't running, then inject\n\
         --wait <secs>    seconds to wait for the game process (default 30)\n\
         --settle <ms>    delay after the process appears (default 1500)\n\
         --help, -h       this message"
    );
}

fn parse_args() -> Result<Args, String> {
    let mut a = Args::default();
    let mut it = std::env::args().skip(1);
    while let Some(arg) = it.next() {
        match arg.as_str() {
            "--dll" => a.dll = Some(PathBuf::from(it.next().ok_or("--dll needs a path")?)),
            "--game" => a.game = Some(PathBuf::from(it.next().ok_or("--game needs a path")?)),
            "--launch" | "-l" => a.launch = true,
            "--wait" => {
                a.wait_secs = it
                    .next()
                    .ok_or("--wait needs <secs>")?
                    .parse()
                    .map_err(|_| "--wait wants a number")?
            }
            "--settle" => {
                a.settle_ms = it
                    .next()
                    .ok_or("--settle needs <ms>")?
                    .parse()
                    .map_err(|_| "--settle wants a number")?
            }
            "--help" | "-h" => {
                print_help();
                std::process::exit(0);
            }
            other => return Err(format!("unknown argument: {other}")),
        }
    }
    Ok(a)
}

/// The DLL to inject: an explicit `--dll`, else `quartz_rs.dll` beside this exe.
fn resolve_dll(explicit: Option<PathBuf>) -> Option<PathBuf> {
    let p = match explicit {
        Some(p) => p,
        None => {
            let mut d = std::env::current_exe().ok()?;
            d.pop();
            d.push(DLL);
            d
        }
    };
    let p = p.canonicalize().unwrap_or(p);
    p.exists().then_some(p)
}

/// Find the game exe: explicit `--game`, else walk up from this exe's dir and
/// the cwd looking for `Build/ModArenaShooter.exe`.
fn find_game(explicit: Option<PathBuf>) -> Option<PathBuf> {
    if let Some(p) = explicit {
        return p.exists().then_some(p);
    }
    let mut roots: Vec<PathBuf> = Vec::new();
    if let Ok(exe) = std::env::current_exe() {
        if let Some(d) = exe.parent() {
            roots.push(d.to_path_buf());
        }
    }
    if let Ok(cwd) = std::env::current_dir() {
        roots.push(cwd);
    }
    for root in roots {
        let mut dir = Some(root.as_path());
        while let Some(d) = dir {
            let cand = d.join("Build").join(TARGET);
            if cand.exists() {
                return Some(cand);
            }
            dir = d.parent();
        }
    }
    None
}

fn is_running() -> bool {
    Process::by_name(TARGET).is_ok()
}

/// Poll for the target process until it appears or `secs` elapse.
fn wait_for_process(secs: u64) -> Option<Process> {
    let deadline = Instant::now() + Duration::from_secs(secs);
    loop {
        if let Ok(p) = Process::by_name(TARGET) {
            return Some(p);
        }
        if Instant::now() >= deadline {
            return None;
        }
        sleep(Duration::from_millis(500));
    }
}

fn main() {
    let args = match parse_args() {
        Ok(a) => a,
        Err(e) => {
            eprintln!("[quartz] {e}\n");
            print_help();
            std::process::exit(2);
        }
    };

    let dll = match resolve_dll(args.dll) {
        Some(d) => d,
        None => {
            eprintln!("[quartz] {DLL} not found next to the injector — build it first:");
            eprintln!("         cargo build --release");
            eprintln!("         (or pass --dll <path>)");
            std::process::exit(1);
        }
    };
    println!("[quartz] dll: {}", dll.display());

    // Launch the game first if asked and it isn't already up.
    if args.launch && !is_running() {
        match find_game(args.game.clone()) {
            Some(game) => {
                println!("[quartz] launching {}", game.display());
                let mut cmd = Command::new(&game);
                if let Some(dir) = game.parent() {
                    cmd.current_dir(dir); // so the Unity player finds its _Data folder
                }
                if let Err(e) = cmd.spawn() {
                    eprintln!("[quartz] launch failed: {e}");
                    std::process::exit(1);
                }
            }
            None => {
                eprintln!("[quartz] --launch given but the game exe wasn't found; pass --game <path>");
                std::process::exit(1);
            }
        }
    }

    println!("[quartz] waiting for {TARGET} (up to {}s)...", args.wait_secs);
    let proc = match wait_for_process(args.wait_secs) {
        Some(p) => p,
        None => {
            eprintln!("[quartz] {TARGET} not running — start the game, or pass --launch");
            std::process::exit(1);
        }
    };

    if args.settle_ms > 0 {
        sleep(Duration::from_millis(args.settle_ms));
    }

    match proc.inject(dll.clone()) {
        Ok(()) => println!("[quartz] injected {} \u{2192} {TARGET}", dll.display()),
        Err(e) => {
            eprintln!("[quartz] inject failed: {e:?}");
            std::process::exit(1);
        }
    }
}
