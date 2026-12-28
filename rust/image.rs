//! Static discovery for the verified, non-PIE 1.0.0 Mach-O only.
use iced_x86::{Code, Decoder, DecoderOptions, Instruction, MemoryOperand, OpKind, Register};

// Matches the range check in enter.asm. Outside it the dispatcher recognizes
// only runtime gates; there is no direct conversion from a guest PC to a pointer.
pub const LIMIT: usize = 0x5ef000;
const BASE: usize = 0x1000;

fn word(b: &[u8], i: usize) -> usize {
    u32::from_le_bytes(b[i..i + 4].try_into().unwrap()) as usize
}

pub struct Image<'a> {
    bytes: &'a [u8],
    pub entrypoints: Vec<u32>,
}

impl<'a> Image<'a> {
    // Caller must verify the entire input digest before using this profile.
    pub fn new(file: &'a [u8]) -> Self {
        let mut text = 0..0;
        let mut stubs = 0..0;
        let mut starts = &[][..];
        let mut p = 28;
        for _ in 0..word(file, 16) {
            match word(file, p) {
                1 => {
                    for j in 0..word(file, p + 48) {
                        let s = p + 56 + 68 * j;
                        let a = word(file, s + 32);
                        let r = a..a + word(file, s + 36);
                        if file[s..].starts_with(b"__text\0") {
                            text = r
                        } else if file[s..].starts_with(b"__symbol_stub\0") {
                            stubs = r
                        }
                    }
                }
                0x26 => {
                    let a = word(file, p + 8);
                    starts = &file[a..a + word(file, p + 12)];
                }
                _ => (),
            }
            p += word(file, p + 4);
        }
        assert!(text.start == 0x3170 && text.end <= stubs.start && stubs.end <= LIMIT);
        let mut functions = vec![];
        let (mut pc, mut delta, mut shift) = (BASE, 0usize, 0);
        for &b in starts {
            delta |= usize::from(b & 127) << shift;
            if b & 128 != 0 {
                shift += 7;
                continue;
            }
            if delta == 0 {
                break;
            }
            pc += delta;
            delta = 0;
            shift = 0;
            if text.contains(&pc) {
                functions.push(pc)
            }
        }
        assert_eq!(functions.len(), 23010);
        // Sweep separately from every known start. Some switches have blocks
        // after an unconditional transfer with no incoming direct references.
        // Restart at direct targets too, even if a data island hid the boundary.
        let mut lengths = vec![0u8; LIMIT];
        let mut work = vec![];
        let decode = |at: usize| {
            Decoder::with_ip(
                32,
                &file[at - BASE..text.end - BASE],
                at as u64,
                DecoderOptions::NONE,
            )
            .decode()
        };
        let mut walk = |mut at: usize, end: usize, work: &mut Vec<usize>| {
            while at < end && lengths[at] == 0 {
                let i = decode(at);
                if matches!(i.op0_kind(), OpKind::NearBranch32) {
                    let target = i.near_branch32() as usize;
                    if text.contains(&target) && lengths[target] == 0 {
                        work.push(target)
                    }
                }
                lengths[at] = i.len() as u8;
                at += i.len();
            }
        };
        functions.push(text.end);
        for pair in functions.windows(2) {
            walk(pair[0], pair[1], &mut work)
        }
        while let Some(target) = work.pop() {
            walk(target, text.end, &mut work)
        }
        for p in stubs.step_by(6) {
            assert_eq!(&file[p - BASE..p - BASE + 2], &[0xff, 0x25]);
            lengths[p] = 6;
        }
        let entrypoints = lengths
            .into_iter()
            .enumerate()
            .filter_map(|(i, n)| (n != 0).then_some(i as u32))
            .collect();
        Self {
            bytes: file,
            entrypoints,
        }
    }
    pub fn instruction(&self, p: u32) -> Instruction {
        let mut i = Decoder::with_ip(
            32,
            &self.bytes[p as usize - BASE..],
            p as u64,
            DecoderOptions::NONE,
        )
        .decode();
        // Synthetic imports match Cpu::names. Only the local translated code
        // changes. Keep guest instruction boundaries and return addresses.
        const INPUT_RESET: u32 = 0x5000_0000;
        const LOAD_NEXT: u32 = 0x5000_1000;
        const CAMERA: u32 = 0x5000_2000;
        const NOTICE_ELAPSED: u32 = 0x5000_3000;
        const WORLD: u32 = 0x5000_4000;
        const GLYPH: u32 = 0x5000_5000;
        // Reserved AOT guest data, shared with WorldSettings. Pool pointers
        // stay 32-bit guest addresses, including in the original free loops.
        const POOL: u32 = 0x1800_0000;
        const PARAMS: u32 = POOL + 4096;
        match p {
            // 1.0.0 glyph-cache misses only. The guest rasterizer can draw a
            // second mask without changing its layout, metrics or allocation.
            0x285dca => redirect_call(&mut i, 0x1f0630, GLYPH),
            0x285ea5 => redirect_call(&mut i, 0x30ce30, GLYPH),
            0x286bca => {
                assert_eq!(i.code(), Code::Add_rm32_imm32);
                assert_eq!(i.op0_register(), Register::ESP);
                assert_eq!(i.immediate32(), 0x23c);
                i = branch_at(i, Code::Call_rel32_32, GLYPH);
            }
            0x1a8c66 => redirect_call(&mut i, 0x2025a, WORLD),
            0x135a5a => redirect_call(&mut i, 0x5ed73e, WORLD),
            0x1bf2a0 | 0x1bf400 => redirect_call(&mut i, 0x1b9e50, WORLD),
            // Keep the actor cull on the original radius. The city's high
            // and low detail profiles can change independently at run time.
            0x76c59 => {
                assert_eq!(i.code(), Code::Mov_r32_rm32);
                assert_eq!(i.memory_displacement32(), 0x5c7f1b);
                i = replace_at(
                    i,
                    Instruction::with2(Code::Mov_r32_imm32, Register::ECX, PARAMS + 16).unwrap(),
                );
            }
            0x1a8c9d | 0x1a8ca3 => {
                let old = if p == 0x1a8c9d { 0x4000 } else { 0x20000 };
                assert_eq!(i.immediate32(), old);
                i.set_immediate32(old * 16);
            }
            // The old bounds of a cell update must use the previous radii
            // after a pause-menu change. Avoid writing past the caller's args.
            0x13d66f | 0x13d704 | 0x13d72b | 0x13d74d | 0x13d81f | 0x13d8ad | 0x13d8d4
            | 0x13d8f2 => {
                let inner = p < 0x13d800;
                assert_eq!(i.memory_base(), Register::EBP);
                assert_eq!(
                    i.memory_displacement32(),
                    if inner { 16 } else { 0xffffff84 }
                );
                absolute(&mut i, PARAMS + if inner { 32 } else { 48 });
            }
            0x7f9d3 | 0x7fb24 | 0x81998 | 0x81b08 | 0x81bc1 | 0x81e6b | 0x82854 | 0x83242
            | 0x83939 | 0x8415e => {
                let base = match p {
                    0x7f9d3 | 0x7fb24 => 0x7f9d2,
                    0x81998 => 0x81969,
                    0x81b08 => 0x819f9,
                    0x81bc1 => 0x81bb0,
                    0x81e6b => 0x81c49,
                    0x82854 => 0x82515,
                    0x83242 | 0x83939 => 0x83017,
                    _ => 0x8407e,
                };
                assert_eq!(i.code(), Code::Lea_r32_m);
                assert_eq!(i.memory_displacement32() + base, 0x689180);
                i.set_memory_displacement32(POOL - base);
            }
            0x7f9d9 | 0x819d9 | 0x81bd4 | 0x81e84 | 0x82864 | 0x83254 | 0x83954 | 0x84174
            | 0x7fb2d => {
                let old = if p == 0x7fb2d { 1024 } else { 256 };
                assert_eq!(i.immediate32(), old);
                i.set_immediate32(old * 4);
            }
            // Size each pool type, then scale the fully resolved per-spawner
            // limit (already adjusted by the game for profile and time).
            0x81add | 0x803da | 0x1a239b => {
                assert_eq!(
                    i.memory_displacement32(),
                    match p {
                        0x81add => 0xfffffbe8,
                        0x803da => 0xffffffe8,
                        _ => 0x7a8348,
                    }
                );
                i = branch_at(i, Code::Call_rel32_32, WORLD);
            }
            0x803f1 => {
                assert_eq!(i.code(), Code::Cmp_rm32_imm8);
                assert_eq!(i.immediate8(), 48);
                let threshold = MemoryOperand::with_displ(PARAMS.into(), 4);
                i = replace_at(
                    i,
                    Instruction::with2(Code::Cmp_r32_rm32, Register::ECX, threshold).unwrap(),
                );
            }
            0x1a93aa => {
                assert_eq!(i.memory_displacement32() + 0x1a8f7b, 0x5f6ea0);
                absolute(&mut i, PARAMS + 4);
            }
            0x82af8 => redirect_call(&mut i, 0x80272, WORLD),
            // Candidate model in ESI, before the parking checks and pool lookup.
            0x827a9 => {
                assert_eq!(i.code(), Code::Mov_r32_rm32);
                assert_eq!(i.op0_register(), Register::EAX);
                assert_eq!(i.memory_base(), Register::EBP);
                assert_eq!(i.memory_displacement32(), 8);
                i = branch_at(i, Code::Call_rel32_32, WORLD);
            }
            0x82889 => redirect_call(&mut i, 0x22cc6, WORLD),
            // First position setter after the spawn rotation. The remaining
            // setters, navigator and physics all reuse this local position.
            0x8298f => {
                assert_eq!(i.code(), Code::Call_rm32);
                assert_eq!(i.memory_base(), Register::EAX);
                assert_eq!(i.memory_displacement32(), 0x6c);
                i = branch_at(i, Code::Call_rel32_32, WORLD);
            }
            0x1a93e8 => redirect_call(&mut i, 0x20ed0, WORLD),
            // Start edge for the three-way navigation scan, after rand() % 3.
            0x58774 => {
                assert_eq!(i.code(), Code::Mov_rm32_r32);
                assert_eq!(i.memory_base(), Register::EBP);
                assert_eq!(i.memory_displacement32(), 0xffffffd8);
                assert_eq!(i.op1_register(), Register::ECX);
                i = branch_at(i, Code::Call_rel32_32, WORLD);
            }
            // Four-wheel suspension after weight transfer and before these
            // four spring offsets are converted to the car's visible pose.
            0xfd4cc => {
                assert_eq!(i.code(), Code::Mov_r32_rm32);
                assert_eq!(i.op0_register(), Register::EAX);
                assert_eq!(i.memory_base(), Register::EDI);
                assert_eq!(i.memory_displacement32(), 0x10);
                i = branch_at(i, Code::Call_rel32_32, WORLD);
            }
            // Moving driver at an approach marker. The stationary branch
            // immediately below this call delivers the native arrival event.
            0xc9cd2 => redirect_call(&mut i, 0x6ed2c, WORLD),
            // Preserve the indirect call's original return address and callee.
            // At 0x6eced both branches have already prepared the steering args.
            // At 0x1a1eb2 the whole fleet has inputs, but the vehicle update
            // has not yet converted the pedals to forces (0x113516).
            0x6eced | 0x1a1eb2 => {
                assert_eq!(i.code(), Code::Call_rm32);
                if p == 0x6eced {
                    assert_eq!(i.op0_register(), Register::ECX);
                } else {
                    assert_eq!(i.memory_base(), Register::ECX);
                    assert_eq!(i.memory_displacement32(), 0xa0);
                }
                i = branch_at(i, Code::Call_rel32_32, WORLD);
            }
            0x7fe99 => redirect_call(&mut i, 0x7fbea, WORLD),
            0x1a1baa => redirect_call(&mut i, 0x1a8f6a, WORLD),
            0x283ce => redirect_call(&mut i, 0x19d72, INPUT_RESET),
            // The minimap groups shops (0x15) and travel markers (0x16)
            // into one skip. Keep travel hidden and send shops through the
            // existing inside-only projection, without pinning them to the rim.
            0x467a0 | 0x467a5 => {
                let (old, kind) = if p == 0x467a0 {
                    (Code::Mov_rm8_r8, 0x16)
                } else {
                    (Code::Cmp_rm8_imm8, 0x15)
                };
                assert_eq!(i.code(), old);
                assert_eq!(i.op0_register(), Register::CL);
                i = replace_at(
                    i,
                    Instruction::with2(Code::Cmp_AL_imm8, Register::AL, kind).unwrap(),
                );
            }
            0x467a2 => {
                assert_eq!(i.code(), Code::Add_rm8_imm8);
                assert_eq!(i.immediate8(), 0xeb);
                i = branch_at(i, Code::Je_rel32_32, 0x468c4);
            }
            0x467a8 => {
                assert_eq!(i.code(), Code::Jb_rel32_32);
                assert_eq!(i.near_branch32(), 0x468c4);
                i = branch_at(i, Code::Je_rel32_32, 0x4681f);
            }
            // The mission table has eight flag words. The script count is
            // only seven, so using it here drops Reginald's entire group.
            0x986d4 => {
                assert_eq!(i.code(), Code::Cmp_rm32_r32);
                assert_eq!(i.memory_base(), Register::EAX);
                assert_eq!(i.memory_displacement32(), 0x3a8);
                assert_eq!(i.op1_register(), Register::EDI);
                let mut cmp = Instruction::with2(Code::Cmp_rm32_imm8, Register::EDI, 8i32).unwrap();
                cmp.set_len(i.len());
                cmp.set_ip32(p);
                i = cmp;
            }
            0x986da => {
                assert_eq!(i.code(), Code::Jg_rel8_32);
                assert_eq!(i.near_branch32(), 0x986b0);
                i.set_code(Code::Jl_rel8_32);
            }
            // The vehicle stores this value and subtracts it on later ticks.
            // Read the game's running millisecond clock, not a frame duration.
            0x1132b2 => {
                assert_eq!(i.code(), Code::Mov_r32_rm32);
                assert_eq!(i.op0_register(), Register::EAX);
                assert_eq!(i.memory_base(), Register::EAX);
                assert_eq!(i.memory_displacement32(), 0x17ad8);
                i.set_memory_base(Register::None);
                i.set_memory_displacement32(0x949adc);
            }
            // The original start tick includes resource setup. Use elapsed
            // time from the first visible notice, keeping the game clock intact.
            0x1b81ef => {
                assert_eq!(i.code(), Code::Sub_r32_rm32);
                assert_eq!(i.op0_register(), Register::EBX);
                assert_eq!(i.memory_base(), Register::EDI);
                assert_eq!(i.memory_displacement32(), 0xc);
                i = branch_at(i, Code::Jmp_rel32_32, NOTICE_ELAPSED);
            }
            // Unsigned greater-than, so 2999 is the final waiting millisecond.
            0x1b81f7 => {
                assert_eq!(i.code(), Code::Cmp_rm32_imm32);
                assert_eq!(i.op0_register(), Register::EBX);
                assert_eq!(i.immediate32(), 14_999);
                i.set_immediate32(2_999);
            }
            // After a complete loading step, EAX holds the next step number.
            0x1b5950 => {
                assert_eq!(i.code(), Code::Jmp_rel8_32);
                assert_eq!(i.near_branch32(), 0x1b5956);
                i.set_near_branch32(LOAD_NEXT);
            }
            // Skip only the four signed clamps to +/-50 in the relative
            // mouse event. ESI and EDI already include the user's sensitivity.
            0x11ce32 => {
                assert_eq!(i.code(), Code::Cmp_rm32_imm8);
                assert_eq!(i.op0_register(), Register::ESI);
                assert_eq!(i.immediate8(), 50);
                i = branch_at(i, Code::Jmp_rel8_32, 0x11ce54);
            }
            // Both sprint handlers already updated the character's running
            // flag. Skip the forced unarm on press and the stale restore on
            // release, leaving manual weapon selection to the game.
            0x11e269 | 0x11e2ae => {
                let (base, offset) = if p == 0x11e269 {
                    (Register::EBP, 0xfffffff0)
                } else {
                    (Register::ESI, 0x48)
                };
                assert_eq!(i.code(), Code::Mov_r32_rm32);
                assert_eq!(i.memory_base(), base);
                assert_eq!(i.memory_displacement32(), offset);
                i = branch_at(i, Code::Jmp_rel32_32, 0x11e2cc);
            }
            // With forward/back held, the two on-foot strafe handlers send
            // +/-10 to camera orbit. Take their ordinary movement paths.
            0x11d881 | 0x11da2f => {
                assert_eq!(i.code(), Code::Call_rel32_32);
                assert_eq!(i.near_branch32(), 0x4547e);
                let strafe = if p == 0x11d881 { 0x11d8ac } else { 0x11da5a };
                i = branch_at(i, Code::Jmp_rel32_32, strafe);
            }
            // Keep the four native character move calls and their speed.
            0x11d8dd | 0x11da8b | 0x11dc00 | 0x11dd50 => {
                assert_eq!(i.code(), Code::Call_rm32);
                assert_eq!(i.op0_register(), Register::ECX);
                i = branch_at(i, Code::Call_rel32_32, CAMERA);
            }
            // On foot, follow is calculated before the mouse orbit.
            0x41ec5 => redirect_call(&mut i, 0x40e50, CAMERA),
            // A lock-on strafe may also zero the yaw inside the orbit.
            0x416e4 => {
                assert_eq!(i.code(), Code::Mov_rm32_imm32);
                assert_eq!(i.memory_base(), Register::EDI);
                assert_eq!(i.memory_displacement32(), 0x34);
                assert_eq!(i.immediate32(), 0);
                i = branch_at(i, Code::Call_rel32_32, CAMERA);
            }
            // The manager has updated the chase camera before calling orbit.
            // Its ground query uses a copy of the final eye, after both
            // interpolators have taken their inputs.
            0x446cf => redirect_call(&mut i, 0x443f0, CAMERA),
            0x447d1 => redirect_call(&mut i, 0x40f00, CAMERA),
            // Orbit, then the normal camera's eye and target follow calls.
            0x4462d => {
                assert_eq!(i.code(), Code::Call_rm32);
                assert_eq!(i.op0_register(), Register::EBX);
                i = branch_at(i, Code::Call_rel32_32, CAMERA);
            }
            0x44714 => redirect_call(&mut i, 0x43da4, CAMERA),
            0x44753 => redirect_call(&mut i, 0x43c48, CAMERA),
            _ => {}
        }
        i
    }
}

fn redirect_call(i: &mut Instruction, original: u32, target: u32) {
    assert_eq!(i.code(), Code::Call_rel32_32);
    assert_eq!(i.near_branch32(), original);
    i.set_near_branch32(target);
}

fn absolute(i: &mut Instruction, address: u32) {
    i.set_memory_base(Register::None);
    i.set_memory_displ_size(4);
    i.set_memory_displacement32(address);
}

fn branch_at(site: Instruction, code: Code, target: u32) -> Instruction {
    replace_at(site, Instruction::with_branch(code, target.into()).unwrap())
}

fn replace_at(site: Instruction, mut branch: Instruction) -> Instruction {
    branch.set_len(site.len());
    branch.set_ip32(site.ip32());
    branch
}
