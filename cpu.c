#include "cpu_common.h"

/* 寄存器字节的高、低四位分别是 rA、rB。F 表示该位置没有寄存器。 */
static int valid_regs(const CPU *cpu)
{
    int a = cpu->rA, b = cpu->rB;
    switch (cpu->icode)
    {
    case I_IRMOVQ:
        return a == RNONE && b != RNONE;
    case I_PUSHQ:
    case I_POPQ:
        return a != RNONE && b == RNONE;
    default:
        return a != RNONE && b != RNONE;
    }
}

/* 每个阶段通过 CPU 结构体中的暂存值传递数据。请补全以下六个阶段。 */

// Stage1 取指：用 pos 逐段读完指令。valP 是顺序后继地址，call 也用它作返回地址。
void fetch(CPU *cpu)
{
    uint64_t pos = cpu->pc;
    uint64_t first = read_mem(cpu, pos++, 1);
    if (cpu->stat != AOK)
        return; /* 越界读会返回 0，不能误判为 halt。 */

    int op = cpu->icode = (int)(first >> 4);
    cpu->ifun = (int)(first & 0xF);
    cpu->rA = cpu->rB = RNONE;
    cpu->valC = 0;

    // 只有条件传送、跳转和算术逻辑指令允许非零功能码。
    int max_fun = 0;
    if (op == I_RRMOVQ || op == I_JMP)
        max_fun = 6;
    if (op == I_ALU)
        max_fun = 3;
    if (op > I_POPQ || cpu->ifun > max_fun)
    {
        cpu->stat = INS;
        return;
    }

    /* TODO: 校验指令和寄存器编码，处理 halt，读取寄存器字节和立即数，计算 valP。完成实现后删除下面的占位状态。 */

    if (op == I_HALT)
    {
        cpu->stat = HLT;
        return; /* 停机时 PC 保持在 halt 所在地址。 */
    }

    // 编码 2 至 6 以及 pushq、popq 带一个寄存器字节。
    if ((op >= I_RRMOVQ && op <= I_ALU) || op == I_PUSHQ || op == I_POPQ)
    {
        uint64_t regs = read_mem(cpu, pos++, 1);
        if (cpu->stat != AOK)
            return;
        cpu->rA = (int)(regs >> 4);
        cpu->rB = (int)(regs & 0xF);
        if (!valid_regs(cpu))
        {
            cpu->stat = INS;
            return;
        }
    }

    // 立即数、地址偏移和跳转目标都按小端序占 8 字节。
    if (op == I_IRMOVQ || op == I_RMMOVQ || op == I_MRMOVQ ||
        op == I_JMP || op == I_CALL)
    {
        cpu->valC = read_mem(cpu, pos, 8);
        if (cpu->stat != AOK)
            return;
        pos += 8;
    }
    cpu->valP = pos;
}

// Stage2 译码：先选源寄存器，再一次性取出旧值，避免写回影响本条指令。
void decode(CPU *cpu)
{
    /* TODO: 根据指令选择源寄存器，将读取的值写入 valA 和 valB。
       栈操作隐式使用 RSP，RNONE 对应的值为 0。 */

    int srcA = RNONE, srcB = RNONE;
    switch (cpu->icode)
    {
    case I_RRMOVQ:
        srcA = cpu->rA;
        break;
    case I_RMMOVQ:
    case I_ALU:
        srcA = cpu->rA;
        srcB = cpu->rB;
        break;
    case I_MRMOVQ:
        srcB = cpu->rB;
        break;
    case I_PUSHQ:
        srcA = cpu->rA;
        srcB = RSP;
        break;
    case I_CALL:
        srcB = RSP;
        break;
    case I_POPQ:
    case I_RET:
        srcA = srcB = RSP;
        break; /* A 用于读栈，B 用于计算新栈顶。 */
    default:
        break;
    }
    cpu->valA = srcA == RNONE ? 0 : cpu->reg[srcA];
    cpu->valB = srcB == RNONE ? 0 : cpu->reg[srcB];
}

// OPq 使用无符号运算保证 64 位回绕，再根据符号位判断有符号溢出。
static void execute_alu(CPU *cpu)
{
    uint64_t a = cpu->valA, b = cpu->valB;
    switch (cpu->ifun)
    {
    case 0:
        cpu->valE = b + a;
        break;
    case 1:
        cpu->valE = b - a;
        break; /* subq rA, rB 的被减数是 rB。 */
    case 2:
        cpu->valE = b & a;
        break;
    case 3:
        cpu->valE = b ^ a;
        break;
    }

    int sa = (int)(a >> 63), sb = (int)(b >> 63);
    cpu->zf = cpu->valE == 0;
    cpu->sf = (int)(cpu->valE >> 63);
    /* 加法看同号、减法看异号，再检查结果是否与 b 异号。逻辑运算清零 OF。 */
    cpu->of = 0;
    if (cpu->ifun == 0)
        cpu->of = (sa == sb && cpu->sf != sb);
    if (cpu->ifun == 1)
        cpu->of = (sa != sb && cpu->sf != sb);
}

// Stage3 执行：只有 OPq 修改条件码，地址和栈指针的加减必须保留原条件码。
void execute(CPU *cpu)
{
    /* TODO: 选择 ALU 操作数并计算 valE。OPq 更新 ZF、SF、OF。
    条件传送和跳转使用 check_cond 计算 cnd。使用无符号运算实现 64 位回绕。 */

    cpu->valE = 0;
    cpu->cnd = 0;
    switch (cpu->icode)
    {
    case I_RRMOVQ:
        cpu->valE = cpu->valA;
        cpu->cnd = check_cond(cpu, cpu->ifun); /* 普通 rrmovq 的条件恒成立。 */
        break;
    case I_JMP:
        cpu->cnd = check_cond(cpu, cpu->ifun);
        break;
    case I_IRMOVQ:
        cpu->valE = cpu->valC;
        break;
    case I_RMMOVQ:
    case I_MRMOVQ:
        cpu->valE = cpu->valB + cpu->valC;
        break; /* 基址 + 偏移 */
    case I_ALU:
        execute_alu(cpu);
        break;
    case I_PUSHQ:
    case I_CALL:
        cpu->valE = cpu->valB - 8;
        break;
    case I_POPQ:
    case I_RET:
        cpu->valE = cpu->valB + 8;
        break;
    default:
        break;
    }
}

// Stage4 访存：压栈写新栈顶，出栈读旧栈顶。通过公共函数检查地址。
void memory_stage(CPU *cpu)
{
    /* TODO: 根据指令访问内存。pushq 写入 valA，call 写入 valP。
      读取操作将结果写入 valM，使用 read_mem 和 write_mem 检查地址 */

    cpu->valM = 0;
    switch (cpu->icode)
    {
    case I_RMMOVQ:
    case I_PUSHQ: /* pushq %rsp 压入译码时保存的旧值。 */
        write_mem(cpu, cpu->valE, 8, cpu->valA);
        break;
    case I_CALL:
        write_mem(cpu, cpu->valE, 8, cpu->valP);
        break;
    case I_MRMOVQ:
        cpu->valM = read_mem(cpu, cpu->valE, 8);
        break;
    case I_POPQ:
    case I_RET:
        cpu->valM = read_mem(cpu, cpu->valA, 8);
        break;
    default:
        break;
    }
}

// Stage5 写回：即使访存触发 ADR，本阶段仍执行。
void write_back(CPU *cpu)
{
    /* TODO: 选择 dstE、dstM 并写入寄存器。
       若两者均为 RSP，valM 应覆盖 valE。 */
    int dstE = RNONE, dstM = RNONE;
    switch (cpu->icode)
    {
    case I_RRMOVQ:
        if (cpu->cnd)
            dstE = cpu->rB;
        break;
    case I_IRMOVQ:
    case I_ALU:
        dstE = cpu->rB;
        break;
    case I_MRMOVQ:
        dstM = cpu->rA;
        break;
    case I_POPQ:
        dstE = RSP;
        dstM = cpu->rA;
        break;
    case I_PUSHQ:
    case I_CALL:
    case I_RET:
        dstE = RSP;
        break;
    default:
        break;
    }

    // popq %rsp 的两个目的寄存器相同，内存值必须覆盖递增后的栈指针。
    if (dstE != RNONE)
        cpu->reg[dstE] = cpu->valE;
    if (dstM != RNONE)
        cpu->reg[dstM] = cpu->valM;
}

// Stage6 更新 PC：call 和跳转使用指令中的目标地址，ret 使用栈中取出的返回地址。
void update_pc(CPU *cpu)
{
    /* TODO: 按 call、条件跳转、ret 或顺序执行选择下一条指令的地址。 */

    switch (cpu->icode)
    {
    case I_CALL:
        cpu->pc = cpu->valC;
        break;
    case I_JMP:
        cpu->pc = cpu->cnd ? cpu->valC : cpu->valP;
        break;
    case I_RET:
        cpu->pc = cpu->valM;
        break;
    default:
        cpu->pc = cpu->valP;
        break;
    }
}
