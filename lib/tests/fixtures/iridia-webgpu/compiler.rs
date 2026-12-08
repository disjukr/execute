//! Standalone feasibility wrapper. Not part of the Execute build/release.
use std::sync::Mutex;

use iridia_ir::interface::Stage;
use iridia_wgsl::{BindingPlan, Pipeline, Profile};

const MAX_SHADER_BYTES: usize = 1 << 20;
struct Workspace { input: [Vec<u8>;2], output: Vec<u8> }
static STATE: Mutex<Workspace> = Mutex::new(Workspace {
    input: [Vec::new(),Vec::new()], output: Vec::new(),
});

// This prototype is a single-threaded private Wasm instance. The test driver
// copies bytes synchronously into this allocation, before the next export.
#[unsafe(no_mangle)]
pub extern "C" fn reserve(stage: usize, len: usize) -> usize {
    if len==0 || len>MAX_SHADER_BYTES { return 0; }
    let mut state=STATE.lock().unwrap();
    let Some(buf)=state.input.get_mut(stage) else {return 0;};
    buf.resize(len,0);
    buf.as_mut_ptr() as usize
}

#[unsafe(no_mangle)]
pub extern "C" fn output_ptr() -> usize { STATE.lock().unwrap().output.as_ptr() as usize }
#[unsafe(no_mangle)]
pub extern "C" fn output_len() -> usize { STATE.lock().unwrap().output.len() }

#[unsafe(no_mangle)]
pub extern "C" fn compile(link: u32) -> u32 {
    let mut state=STATE.lock().unwrap();
    let result=write_pair(&state.input,link);
    let (status,value)=match result {
        Ok(value)=>(0,value),
        Err(error)=>(1,serde_json::json!({"error":error})),
    };
    state.output=serde_json::to_vec(&value).unwrap();
    status
}

fn write_pair(input: &[Vec<u8>;2],link: u32)->Result<serde_json::Value,String> {
    if link>1 { return Err("unsupported pipeline linking mode".into()); }
    let profile=Profile::BROWSER;
    let mut vs=iridia_dxbc::ir::lift(&input[0]).map_err(|e|format!("vertex DXBC: {e}"))?;
    let mut ps=iridia_dxbc::ir::lift(&input[1]).map_err(|e|format!("pixel DXBC: {e}"))?;
    if vs.stage!=Stage::Vertex || ps.stage!=Stage::Pixel {
        return Err("wrong stage for a vertex/pixel pair".into());
    }
    iridia_passes::prepare(&mut vs).map_err(|e|e.to_string())?;
    iridia_passes::prepare(&mut ps).map_err(|e|e.to_string())?;
    let mut vs_plan=BindingPlan::new(&vs.interface,profile.bindings)?;
    let ps_plan=BindingPlan::new(&ps.interface,profile.bindings)?;
    // This experiment only handles the fixture's small uniform-only plan.
    // Independently numbered stage registers must not alias at the GPU.
    if !vs_plan.counters.is_empty() || !ps_plan.counters.is_empty() ||
        vs_plan.bindings.iter().chain(&ps_plan.bindings).any(|b| b.group!=0 || b.binding>=16) {
        return Err("unsupported fixture binding plan".into());
    }
    for binding in &mut vs_plan.bindings { binding.binding+=16; }
    let vp=Pipeline{plan:vs_plan,feeds:if link==1 {Some(&ps.interface)} else {None}};
    let pp=Pipeline{plan:ps_plan,feeds:None};
    let vs_written=iridia_wgsl::wgsl_for(&vs,&profile,&vp).map_err(|e|e.to_string())?;
    let ps_written=iridia_wgsl::wgsl_for(&ps,&profile,&pp).map_err(|e|e.to_string())?;
    let binds=|p:&Pipeline| p.plan.bindings.iter().map(|b|(b.name.as_str().to_owned(),b.group,b.binding))
        .collect::<Vec<_>>();
    Ok(serde_json::json!({
        "vertex":vs_written.text,"fragment":ps_written.text,
        "vertexBindings":binds(&vp),"fragmentBindings":binds(&pp),
        "notes":[vs.notes,ps.notes,vs_written.notes,ps_written.notes],
    }))
}

// Separate optional artifact: the original pair-only Wasm admission stays
// unchanged. No production compiler or checked-in generated Wasm.
#[cfg(feature = "stages")]
#[path = "compiler-stage.rs"]
mod stages;
