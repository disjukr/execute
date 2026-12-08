//! Independently validate an original DXBC stage for the fixture’s Shader Model 4 inputs.
use iridia_ir::interface::{ScalarType, Stage, SystemValue, Varying};
use iridia_wgsl::{BindingPlan, Pipeline, Profile};
use serde_json::{Value, json};

use super::STATE;

fn report(v: &Varying) -> Result<Value, String> {
    let address = v.provenance.d3d.ok_or("signature has no DXBC register provenance")?;
    let system = match v.system {
        None => "none",
        Some(SystemValue::ClipPosition) => "position",
        Some(SystemValue::Target(0)) => "target0",
        _ => return Err("unsupported fixture system value".into()),
    };
    if v.value.scalar != ScalarType::Float || v.value.width != 4 || address.mask != 15 ||
        address.register != 0 || !v.used || v.interp.is_some() {
        return Err("signature outside the exact fixture profile".into());
    }
    if v.label.name.len() > 32 || !v.label.name.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_') {
        return Err("invalid signature label".into());
    }
    Ok(json!({
        "semantic": v.label.name, "index": v.label.index, "system": system, "type": "float32",
        "width": v.value.width, "register": address.register, "mask": address.mask,
        "readWriteMask": address.read_write_mask,
    }))
}

fn stage(bytes: &[u8], shader: Stage) -> Result<Value, String> {
    if bytes.len() > 65536 {
        return Err("shader byte size exceeds the single-stage fixture limit".into());
    }
    let mut program = iridia_dxbc::ir::lift(bytes).map_err(|e| format!("DXBC: {e}"))?;
    if program.stage != shader {
        return Err("wrong shader stage".into());
    }

    // Capture the immutable original input/output records before any
    // canonicalization, optimization, or resource planning can change them.
    if !program.interface.resources.is_empty() || program.interface.outputs.len() != 1 {
        return Err("resource or output outside the fixture profile".into());
    }
    let output = report(&program.interface.outputs[0])?;
    let input = match shader {
        Stage::Vertex if program.interface.inputs.len() == 1 =>
            json!(report(&program.interface.inputs[0])?),
        Stage::Pixel if program.interface.inputs.is_empty() => Value::Null,
        _ => return Err("input outside the fixture profile".into()),
    };

    iridia_passes::prepare(&mut program).map_err(|e| e.to_string())?;
    let profile = Profile::BROWSER;
    let plan = BindingPlan::new(&program.interface, profile.bindings)?;
    if !plan.bindings.is_empty() || !plan.counters.is_empty() {
        return Err("resource plan outside the isolated profile".into());
    }
    let wgsl = iridia_wgsl::wgsl_for(&program, &profile, &Pipeline {plan, feeds: None})
        .map_err(|e| e.to_string())?;
    Ok(json!({"stage": if shader == Stage::Vertex {"vertex"} else {"pixel"},
        "input": input, "output": output, "wgsl": wgsl.text}))
}

#[unsafe(no_mangle)]
pub extern "C" fn compile_stage(which: usize) -> u32 {
    let mut state = STATE.lock().unwrap();
    let result = match which {
        0 => stage(&state.input[0], Stage::Vertex),
        1 => stage(&state.input[1], Stage::Pixel),
        _ => Err("invalid shader stage".into()),
    };
    let (status,value) = match result {
        Ok(value) => (0,value),
        Err(error) => (1,json!({"error":error})),
    };
    state.output = serde_json::to_vec(&value).unwrap();
    status
}
