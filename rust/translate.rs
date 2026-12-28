//! i386 -> AMD64, with the flat guest address space based at r15.
//! esp lives in r12d. r9 is the sole return/indirect dispatch gate.
//! A guest call never pushes a host address or uses the host return stack.
use crate::image::{Image, LIMIT};
use iced_x86::{
    Code, CodeSize, Encoder, FlowControl, Instruction, MemoryOperand, Mnemonic, OpKind,
    Register as R,
};
use std::collections::BTreeMap;

pub struct Output {
    pub code: Vec<u8>,
    pub index: Vec<u32>,
}

struct Emitter {
    enc: Encoder,
    buf: Vec<u8>,
    forward: Vec<(usize, u32)>,
}

// Context::direction in backend.hpp. CLD and STD never change the host DF.
const DIRECTION: i64 = 564;

fn address_reg(r: R) -> Option<R> {
    match r {
        R::None => Some(R::None),
        R::ESP => Some(R::R12),
        _ if r.is_gpr32() => Some(r.full_register()),
        _ => None,
    }
}

impl Emitter {
    fn emit(&mut self, i: Instruction) -> Option<()> {
        self.enc.set_buffer(std::mem::take(&mut self.buf));
        let result = self.enc.encode(&i, 0);
        self.buf = self.enc.take_buffer();
        result.ok().map(|_| ())
    }
    fn bytes(&mut self, b: &[u8]) {
        self.buf.extend_from_slice(b)
    }
    fn imm(&mut self, v: u32) {
        self.bytes(&v.to_le_bytes())
    }
    fn reg_imm(&mut self, r: R, v: u32) {
        self.emit(Instruction::with2(Code::Mov_r32_imm32, r, v).unwrap())
            .unwrap()
    }
    fn gate(&mut self, pc: u32) {
        self.reg_imm(R::R11D, pc);
        self.bytes(&[0x41, 0xff, 0xe1]); // jmp r9
    }
    fn branch(&mut self, pc: u32, target: u32, cc: Option<u8>, index: &[u32]) {
        if target <= pc || target >= LIMIT as u32 {
            let start = self.buf.len();
            if let Some(c) = cc {
                self.bytes(&[0x70 + (c ^ 1), 0]);
            }
            // A known back edge can jump straight to its translated instruction.
            // LEA/JRCXZ preserve the guest flags. Commit the decrement only on
            // the fast path. At budget 1, dispatch consumes the final tick and
            // reports the target PC, exactly as for an indirect branch.
            if let Some(&to) = index.get(target as usize).filter(|&&to| to != 0) {
                self.bytes(&[0x41, 0x89, 0xc8]); // mov r8d,ecx
                self.bytes(&[0x41, 0x8d, 0x4d, 0xff]); // lea ecx,[r13-1]
                self.bytes(&[0xe3, 11]); // jrcxz slow
                self.bytes(&[0x41, 0x89, 0xcd]); // mov r13d,ecx
                self.bytes(&[0x44, 0x89, 0xc1]); // mov ecx,r8d
                self.bytes(&[0xe9]);
                self.imm(to.wrapping_sub(self.buf.len() as u32 + 4));
                self.bytes(&[0x44, 0x89, 0xc1]); // slow: mov ecx,r8d
            }
            self.gate(target);
            if cc.is_some() {
                self.buf[start + 1] = (self.buf.len() - start - 2) as u8;
            }
        } else {
            if let Some(c) = cc {
                self.bytes(&[0x0f, 0x80 + c])
            } else {
                self.bytes(&[0xe9])
            }
            self.forward.push((self.buf.len(), target));
            self.imm(0);
        }
    }
    fn stack(&mut self, delta: i32) {
        let mem = MemoryOperand::with_base_displ(R::R12, delta.into());
        self.emit(Instruction::with2(Code::Lea_r32_m, R::R12D, mem).unwrap())
            .unwrap()
    }
    fn push(&mut self, val: Result<R, u32>) {
        self.stack(-4);
        let mem = MemoryOperand::with_base_index(R::R15, R::R12);
        let store = match val {
            Ok(r) => Instruction::with2(Code::Mov_rm32_r32, mem, r),
            Err(v) => Instruction::with2(Code::Mov_rm32_imm32, mem, v),
        };
        self.emit(store.unwrap()).unwrap()
    }
    fn pop(&mut self, r: R, extra: u16) {
        let mem = MemoryOperand::with_base_index(R::R15, R::R12);
        self.emit(Instruction::with2(Code::Mov_r32_rm32, r, mem).unwrap())
            .unwrap();
        self.stack(4 + extra as i32);
    }
    fn ea(&mut self, i: &Instruction, dst: R) -> Option<()> {
        // Compute the effective address modulo 2^32 before adding the host
        // base. This also preserves signed displacements in call/pop PIC.
        let base = address_reg(i.memory_base())?;
        let index = address_reg(i.memory_index())?;
        let d = i.memory_displacement32();
        if base == R::None && index == R::None {
            self.reg_imm(dst, d)
        } else {
            let mem = MemoryOperand::with_base_index_scale_displ_size(
                base,
                index,
                i.memory_index_scale(),
                d as i32 as i64,
                if d == 0 { 0 } else { 1 },
            );
            self.emit(Instruction::with2(Code::Lea_r32_m, dst, mem).ok()?)?;
        }
        Some(())
    }
    fn operand(&mut self, i: &Instruction, dst: R) -> Option<()> {
        match i.op0_kind() {
            OpKind::Register => self.emit(
                Instruction::with2(Code::Mov_r32_rm32, dst, guest_reg(i.op0_register())?).ok()?,
            ),
            OpKind::Memory => {
                self.ea(i, R::R10D)?;
                self.emit(
                    Instruction::with2(
                        Code::Mov_r32_rm32,
                        dst,
                        MemoryOperand::with_base_index(R::R15, R::R10),
                    )
                    .ok()?,
                )
            }
            _ => None,
        }
    }
    fn string(&mut self, i: &Instruction) -> Option<()> {
        // The address-size override would use CX, SI and DI, not their
        // 32-bit counterparts. Do not silently widen those instructions.
        if !matches!(i.op0_kind(), OpKind::MemoryESEDI | OpKind::MemorySegESI) {
            return None;
        }
        // Each iteration re-zero-extends ESI/EDI, even at the 32-bit wrap.
        // jrcxz and lea leave the guest comparison flags intact.
        let rep = i.has_rep_prefix() || i.has_repne_prefix();
        let start = self.buf.len();
        if rep {
            self.bytes(&[0xe3, 0])
        }
        let mov = i.code() == Code::Movsd_m32_m32;
        let cmp = i.code() == Code::Cmpsb_m8_m8;
        let src = MemoryOperand::with_base_index(R::R15, R::RSI);
        let dst = MemoryOperand::with_base_index(R::R15, R::RDI);
        if cmp {
            self.emit(Instruction::with2(Code::Mov_r8_rm8, R::R8L, src).ok()?)?;
            self.emit(Instruction::with2(Code::Cmp_r8_rm8, R::R8L, dst).ok()?)?;
        } else {
            if mov {
                self.emit(Instruction::with2(Code::Mov_r32_rm32, R::R8D, src).ok()?)?;
            }
            self.emit(
                Instruction::with2(Code::Mov_rm32_r32, dst, if mov { R::R8D } else { R::EAX })
                    .ok()?,
            )?;
        }
        // Use the signed direction as an index. LEA wraps each pointer at
        // 32 bits and leaves the CMPSB result (or incoming flags) intact.
        let direction = MemoryOperand::with_base_displ(R::R14, DIRECTION);
        self.emit(Instruction::with2(Code::Mov_r32_rm32, R::R10D, direction).ok()?)?;
        let advance = |r: R| {
            let mem = MemoryOperand::with_base_index_scale(
                r.full_register(),
                R::R10,
                if cmp { 1 } else { 4 },
            );
            Instruction::with2(Code::Lea_r32_m, r, mem).ok()
        };
        if mov || cmp {
            self.emit(advance(R::ESI)?)?;
        }
        self.emit(advance(R::EDI)?)?;
        if rep {
            self.bytes(&[0x8d, 0x49, 0xff, 0xe3, if cmp { 11 } else { 9 }]); // --ecx, jrcxz end
            if cmp {
                self.bytes(&[if i.has_repne_prefix() { 0x74 } else { 0x75 }, 9]);
            }
            self.gate(i.ip32());
            self.buf[start + 1] = (self.buf.len() - start - 2) as u8;
        }
        Some(())
    }
    fn translate(&mut self, mut i: Instruction, index: &[u32]) -> Option<()> {
        use Code::*;
        let pc = i.ip32();
        let next = i.next_ip32();
        if i.is_invalid()
            || i.is_privileged()
            || i.has_segment_prefix() && i.mnemonic() != Mnemonic::Nop
            // BT with a register bit index adds a second, signed offset to
            // the effective address. It cannot use the normal memory rewrite.
            || (i.mnemonic() == Mnemonic::Bt && i.op0_kind() == OpKind::Memory &&
                i.op1_kind() == OpKind::Register)
        {
            return None;
        }
        // Fixed 1.0.0 collision loops. The three leaf calls use the read-only
        // table preceding dispatch in enter.asm. The normal translation still
        // handles hits, the last iteration and all time-slice exits.
        match pc {
            0x1b8e99 => {
                assert_eq!(i.code(), Ja_rel8_32);
                assert_eq!(i.near_branch32(), 0x1b8ec0);
                self.bytes(&[0x76, 9]); // jbe hit (skip the call and rel32 jump)
                self.bytes(&[0x41, 0xff, 0x51, 0xf8]); // call [r9-8]
                self.branch(pc, i.near_branch32(), None, index);
                return Some(());
            }
            0x1b9cff | 0x1ba00f => {
                let remove = pc == 0x1b9cff;
                assert_eq!(i.code(), Imul_r32_rm32_imm8);
                assert_eq!(i.memory_base(), if remove { R::EDX } else { R::ECX });
                assert_eq!(i.immediate8(), 28);
                self.bytes(&[0x41, 0xff, 0x51, if remove { 0xf0 } else { 0xe8 }]);
            }
            _ => (),
        }
        if i.is_jcc_short_or_near() && i.op0_kind() == OpKind::NearBranch32 {
            self.branch(
                pc,
                i.near_branch32(),
                Some(i.condition_code() as u8 - 1),
                index,
            );
            return Some(());
        }
        match i.code() {
            // Deliberate i386 traps must report the faulting guest PC via
            // the backend's illegal-instruction handler, even on fallthrough.
            Ud2 => self.bytes(&[0x0f, 0x0b]),
            Call_rel32_32 | Jmp_rel32_32 | Jmp_rel8_32 => {
                if i.code() == Call_rel32_32 {
                    self.push(Err(next));
                }
                if next != i.near_branch32() {
                    self.branch(pc, i.near_branch32(), None, index)
                }
            }
            Call_rm32 | Jmp_rm32 => {
                self.operand(&i, R::R11D)?;
                if i.code() == Call_rm32 {
                    self.push(Err(next));
                }
                self.bytes(&[0x41, 0xff, 0xe1]);
            }
            Retnd | Retnd_imm16 => {
                self.pop(
                    R::R11D,
                    if i.code() == Retnd_imm16 {
                        i.immediate16()
                    } else {
                        0
                    },
                );
                self.bytes(&[0x41, 0xff, 0xe1]);
            }
            Push_r32 | Push_rm32 => {
                self.operand(&i, R::R8D)?;
                self.push(Ok(R::R8D))
            }
            Pushd_imm32 => self.push(Err(i.immediate32())),
            Pushd_imm8 => self.push(Err(i.immediate8to32() as u32)),
            Pop_r32 if i.op0_register() != R::ESP => self.pop(guest_reg(i.op0_register())?, 0),
            Leaved => {
                self.bytes(&[0x41, 0x89, 0xec]);
                self.pop(R::EBP, 0)
            } // mov r12d,ebp
            Pushfd => {
                self.bytes(&[0x41, 0xff, 0x51, 0xe0]); // call [r9-32]: readGuestFlags
                self.push(Ok(R::R8D))
            }
            Popfd => {
                self.pop(R::R8D, 0);
                self.bytes(&[0x41, 0xff, 0x51, 0xd8]); // call [r9-40]: loadGuestFlags
            }
            Cld | Std => {
                let direction = MemoryOperand::with_base_displ(R::R14, DIRECTION);
                let step = if i.code() == Cld { 1i32 } else { -1 };
                self.emit(Instruction::with2(Mov_rm32_imm32, direction, step).ok()?)?;
            }
            Lea_r32_m => self.ea(&i, guest_reg(i.op0_register())?)?,
            Stosd_m32_EAX | Cmpsb_m8_m8 | Movsd_m32_m32 => self.string(&i)?,
            _ if i.mnemonic() == Mnemonic::Nop => self.bytes(&[0x90]),
            _ => {
                if i.flow_control() != FlowControl::Next
                    || i.is_stack_instruction()
                    || !ordinary(i.mnemonic())
                {
                    return None;
                }
                i.set_code(match i.code() {
                    Inc_r32 => Inc_rm32,
                    Dec_r32 => Dec_rm32,
                    Inc_r16 => Inc_rm16,
                    Dec_r16 => Dec_rm16,
                    Mov_EAX_moffs32 => Mov_r32_rm32,
                    Mov_moffs32_EAX => Mov_rm32_r32,
                    Mov_AL_moffs8 => Mov_r8_rm8,
                    Mov_moffs8_AL => Mov_rm8_r8,
                    Mov_AX_moffs16 => Mov_r16_rm16,
                    Mov_moffs16_AX => Mov_rm16_r16,
                    other => other,
                });
                i.set_code_size(CodeSize::Code64);
                // A REX prefix would rename AH..BH. Temporarily borrow RSI as
                // a legacy address register for high-byte loads and stores.
                let high = (0..i.op_count()).any(|op| {
                    i.op_kind(op) == OpKind::Register
                        && matches!(i.op_register(op), R::AH | R::BH | R::CH | R::DH)
                });
                let mut borrowed = false;
                for op in 0..i.op_count() {
                    match i.op_kind(op) {
                        OpKind::Register => i.set_op_register(op, guest_reg(i.op_register(op))?),
                        OpKind::Memory => {
                            self.ea(&i, R::R10D)?;
                            if high {
                                self.emit(
                                    Instruction::with2(
                                        Lea_r64_m,
                                        R::R10,
                                        MemoryOperand::with_base_index(R::R15, R::R10),
                                    )
                                    .ok()?,
                                )?;
                                self.emit(Instruction::with2(Xchg_rm64_r64, R::RSI, R::R10).ok()?)?;
                                borrowed = true;
                                i.set_memory_base(R::RSI);
                                i.set_memory_index(R::None);
                            } else {
                                i.set_memory_base(R::R15);
                                i.set_memory_index(R::R10);
                            }
                            i.set_memory_index_scale(1);
                            i.set_memory_displacement64(0);
                            i.set_memory_displ_size(0);
                        }
                        OpKind::Immediate8
                        | OpKind::Immediate16
                        | OpKind::Immediate32
                        | OpKind::Immediate8to32
                        | OpKind::Immediate8to16 => (),
                        _ => return None,
                    }
                }
                self.emit(i)?;
                if borrowed {
                    self.emit(Instruction::with2(Xchg_rm64_r64, R::RSI, R::R10).ok()?)?;
                }
            }
        }
        Some(())
    }
}

fn guest_reg(r: R) -> Option<R> {
    match r {
        R::ESP => Some(R::R12D),
        R::SP => Some(R::R12W),
        _ if r.is_gpr8() || r.is_gpr16() || r.is_gpr32() || r.is_xmm() || r.is_st() => Some(r),
        _ => None,
    }
}

fn ordinary(m: Mnemonic) -> bool {
    use Mnemonic::*;
    matches!(
        m,
        Mov | Cmp
            | Test
            | Movss
            | Add
            | Sub
            | Movzx
            | Mulss
            | Xor
            | Addss
            | Inc
            | Shl
            | Dec
            | And
            | Movaps
            | Subss
            | Sar
            | Or
            | Ucomiss
            | Imul
            | Cvtsi2ss
            | Shr
            | Movsx
            | Movsd
            | Xorps
            | Fstp
            | Divss
            | Xadd
            | Cvttss2si
            | Pxor
            | Cmove
            | Mulsd
            | Sete
            | Cvtsd2ss
            | Cvtss2sd
            | Cmovne
            | Neg
            | Sqrtss
            | Fld
            | Movapd
            | Cmovbe
            | Setne
            | Ucomisd
            | Addsd
            | Cmovae
            | Subsd
            | Sbb
            | Idiv
            | Minss
            | Not
            | Cmovle
            | Maxss
            | Cmovb
            | Andps
            | Div
            | Cwde
            | Cmovg
            | Movd
            | Cvtsi2sd
            | Divsd
            | Cmpss
            | Cvttsd2si
            | Mul
            | Cmova
            | Setnp
            | Orps
            | Cmovge
            | Cmovs
            | Andnps
            | Fxch
            | Seta
            | Xorpd
            | Setb
            | Cmovns
            | Fst
            | Orpd
            | Cmovl
            | Setg
            | Cdq
            | Cvtdq2pd
            | Setbe
            | Bt
            | Andpd
            | Adc
            | Setp
            | Setae
            | Fldz
            | Cmpsd
            | Setl
            | Sqrtsd
            | Subpd
            | Rol
            | Andnpd
            | Punpckldq
            | Setge
            | Maxsd
            | Fldcw
            | Ror
            | Setle
            | Cvttps2dq
            | Minsd
            | Paddd
            | Por
            | Pslld
            | Subps
            | Cvttpd2dq
            | Psllq
            | Bswap
            | Addpd
            | Movhpd
            | Fistp
            | Fld1
            | Fild
            | Fnstcw
            | Bsr
            | Bsf
            | Cbw
            | Cmpxchg
            | Shld
            | Cpuid
            | Xchg
            | Clc
            | Setns
            | Sets
    )
}

pub fn build(image: &Image) -> Output {
    let mut a = Emitter {
        enc: Encoder::new(64),
        buf: vec![0xcc; 16],
        forward: vec![],
    };
    let mut index = vec![0u32; LIMIT];
    let mut omitted = BTreeMap::new();
    for (k, &pc) in image.entrypoints.iter().enumerate() {
        let i = image.instruction(pc);
        let mark = a.buf.len();
        index[pc as usize] = mark as u32;
        if a.translate(i, &index).is_none() {
            a.buf.truncate(mark);
            // Route unsupported encodings back to the host with their exact PC.
            // r9+gate is never invoked recursively on an unsupported offset.
            index[pc as usize] = 0;
            a.gate(pc);
            let e = omitted.entry(i.code()).or_insert((0, pc));
            e.0 += 1;
        } else if image.entrypoints.get(k + 1) != Some(&i.next_ip32()) {
            a.gate(i.next_ip32());
        }
    }
    // A missing target gets its own diagnostic thunk, never an offset into data.
    for (pos, dest) in std::mem::take(&mut a.forward) {
        let mut to = index[dest as usize];
        if to == 0 {
            to = a.buf.len() as u32;
            a.gate(dest)
        }
        a.buf[pos..pos + 4].copy_from_slice(&(to as i32 - pos as i32 - 4).to_le_bytes());
    }
    let n = index.iter().filter(|&&x| x != 0).count();
    println!(
        "AOT {n} sites, {} bytes, {} unhandled candidates (includes padding and data)",
        a.buf.len(),
        image.entrypoints.len() - n
    );
    if std::env::var_os("GMV_AOT_VERBOSE").is_some() {
        for (kind, (count, first)) in omitted {
            println!("  {kind:?} x{count} first {first:#x}")
        }
    }
    Output { code: a.buf, index }
}

#[cfg(test)]
mod tests {
    use super::*;
    use iced_x86::{Decoder, DecoderOptions};

    fn translated(bytes: &[u8]) -> Option<Vec<Instruction>> {
        let mut emitter = Emitter {
            enc: Encoder::new(64),
            buf: vec![],
            forward: vec![],
        };
        let i = Decoder::with_ip(32, bytes, 0x3000, DecoderOptions::NONE).decode();
        emitter.translate(i, &[])?;
        let instructions: Vec<_> = Decoder::new(64, &emitter.buf, DecoderOptions::NONE)
            .into_iter()
            .collect();
        assert!(instructions.iter().all(|i| !i.is_invalid()));
        Some(instructions)
    }

    #[test]
    fn stack_and_effective_addresses_stay_32_bit() {
        let i = translated(&[0x8b, 0x44, 0x8c, 0xfc]).unwrap(); // mov eax,[esp+ecx*4-4]
        assert_eq!(i[0].op0_register(), R::R10D);
        assert_eq!(i[0].memory_base(), R::R12);
        assert_eq!(i[0].memory_index(), R::RCX);
        assert_eq!(i[0].memory_index_scale(), 4);
        assert_eq!(i[0].memory_displacement32(), 0xffff_fffc);
        assert_eq!((i[1].memory_base(), i[1].memory_index()), (R::R15, R::R10));
        let call = translated(&[0xe8, 0, 0, 0, 0]).unwrap(); // PIC call to next instruction
        assert_eq!(call[0].op0_register(), R::R12D);
        assert_eq!(call[1].immediate32(), 0x3005);
        assert_eq!(call.len(), 2);
    }

    #[test]
    fn high_byte_and_legacy_inc_are_preserved() {
        let i = translated(&[0x88, 0x26]).unwrap(); // mov [esi],ah
        assert_eq!(i[2].mnemonic(), Mnemonic::Xchg);
        assert_eq!(i[3].memory_base(), R::RSI);
        assert_eq!(i[3].op1_register(), R::AH);
        assert_eq!(i[4].mnemonic(), Mnemonic::Xchg);
        assert_eq!(translated(&[0x66, 0x40]).unwrap()[0].code(), Code::Inc_rm16);
    }

    #[test]
    fn unresolved_back_edges_indirect_jumps_and_returns_use_dispatch() {
        for bytes in [
            &[0x75, 0xfe][..],
            &[0xff, 0xe0],
            &[0xc2, 0x10, 0],
            &[0xf3, 0xa5],
            &[0xf3, 0xa6],
        ] {
            let i = translated(bytes).unwrap();
            let jump = i.last().unwrap();
            assert_eq!(jump.mnemonic(), Mnemonic::Jmp);
            assert_eq!(jump.op0_register(), R::R9);
            assert!(i
                .iter()
                .filter(|x| x.flow_control() == FlowControl::ConditionalBranch)
                .all(|x| x.near_branch64() == jump.next_ip()));
        }
    }

    #[test]
    fn known_back_edge_preserves_flags_ecx_and_the_budget_exit() {
        let mut emitter = Emitter {
            enc: Encoder::new(64),
            buf: vec![0x90; 20],
            forward: vec![],
        };
        let i = Decoder::with_ip(32, &[0x75, 0xfd], 2, DecoderOptions::NONE).decode();
        emitter.translate(i, &[0, 16, 20]).unwrap();
        let code: Vec<_> = Decoder::with_ip(64, &emitter.buf[20..], 20, DecoderOptions::NONE)
            .into_iter()
            .collect();
        assert_eq!(code[0].mnemonic(), Mnemonic::Je);
        assert_eq!(code[0].near_branch64(), emitter.buf.len() as u64);
        assert_eq!(code[1].op0_register(), R::R8D);
        assert_eq!(code[1].op1_register(), R::ECX);
        assert_eq!(code[2].mnemonic(), Mnemonic::Lea);
        assert_eq!(code[2].op0_register(), R::ECX);
        assert_eq!(code[2].memory_base(), R::R13);
        assert_eq!(code[2].memory_displacement64(), u64::MAX);
        assert_eq!(code[3].mnemonic(), Mnemonic::Jrcxz);
        assert_eq!(code[3].near_branch64(), code[7].ip());
        assert_eq!(code[4].op0_register(), R::R13D);
        assert_eq!(code[4].op1_register(), R::ECX);
        for restore in [code[5], code[7]] {
            assert_eq!(restore.op0_register(), R::ECX);
            assert_eq!(restore.op1_register(), R::R8D);
        }
        assert_eq!(code[6].near_branch64(), 16);
        assert_eq!(code[8].op0_register(), R::R11D);
        assert_eq!(code[8].immediate32(), 1);
        assert_eq!(code[9].op0_register(), R::R9);
    }

    #[test]
    fn direction_changes_only_write_the_guest_step() {
        for (byte, step) in [(0xfc, 1), (0xfd, u32::MAX)] {
            let i = translated(&[byte]).unwrap();
            assert_eq!(i.len(), 1);
            assert_eq!(i[0].code(), Code::Mov_rm32_imm32);
            assert_eq!(i[0].memory_base(), R::R14);
            assert_eq!(i[0].memory_displacement64(), DIRECTION as u64);
            assert_eq!(i[0].immediate32(), step);
        }
    }

    #[test]
    fn unsupported_encodings_do_not_fall_through() {
        for bytes in [
            &[0x0f, 0x05][..],
            &[0xf4],
            &[0x67, 0xf3, 0xa5],
            &[0x67, 0xf3, 0xa6],
            &[0x67, 0xf3, 0xab],
            &[0x64, 0x8b, 0x03],
            &[0x0f, 0xa3, 0x08],
        ] {
            assert!(translated(bytes).is_none());
        }
    }
}
