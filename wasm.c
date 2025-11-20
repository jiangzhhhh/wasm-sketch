#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// WASM值类型
typedef union {
  int32_t i32;
  int64_t i64;
  float f32;
  double f64;
} wasm_value_t;

// 操作码定义
typedef enum {
  OP_CALL = 0x10,
  OP_LOCAL_GET = 0x20,
  OP_LOCAL_TEE = 0x22,
  OP_GLOBAL_GET = 0x23,
  OP_GLOBAL_SET = 0x24,
  OP_I32_CONST = 0x41,
  OP_I32_SUB = 0x6B,
  OP_I32_ADD = 0x6A,
  OP_F32_STORE = 0x38,
  OP_F32_LOAD = 0x2A,
  OP_F32_ADD = 0x92,
  OP_RETURN = 0x0F,
  OP_END = 0x0B
} opcode_t;

// 函数结构
typedef struct {
  uint32_t type_index;  // 函数类型索引
  uint32_t local_count; // 局部变量数量
  uint32_t param_count; // 参数数量
  uint8_t *code;        // 函数体字节码
  uint32_t code_length; // 代码长度
} wasm_func_t;

// 栈帧结构
typedef struct stack_frame {
  wasm_func_t *func;          // 当前执行的函数
  uint32_t pc;                // 程序计数器
  wasm_value_t *locals;       // 局部变量空间（包括参数）
  struct stack_frame *caller; // 调用者栈帧
} stack_frame_t;

// 虚拟机状态
typedef struct {
  stack_frame_t *call_stack;   // 调用栈顶
  wasm_value_t *operand_stack; // 操作数栈
  uint32_t operand_sp;         // 操作数栈指针
  uint32_t operand_capacity;   // 操作数栈容量

  wasm_func_t *functions; // 函数表
  uint32_t func_count;   // 函数数量

  uint8_t *memory;       // 线性内存
  uint32_t memory_size;  // 内存大小（字节）
  uint32_t memory_capacity; // 内存容量

  wasm_value_t *globals; // 全局变量
  uint32_t global_count; // 全局变量数量
} wasm_vm_t;

// 初始化虚拟机
wasm_vm_t *vm_create() {
  wasm_vm_t *vm = malloc(sizeof(wasm_vm_t));
  vm->call_stack = NULL;
  vm->operand_capacity = 1024;
  vm->operand_stack = malloc(sizeof(wasm_value_t) * vm->operand_capacity);
  vm->operand_sp = 0;
  vm->functions = NULL;
  vm->func_count = 0;
  vm->memory_capacity = 65536; // 64KB
  vm->memory = calloc(vm->memory_capacity, 1);
  vm->memory_size = vm->memory_capacity;
  vm->globals = NULL;
  vm->global_count = 0;
  return vm;
}

// 压入操作数栈
void push_operand(wasm_vm_t *vm, wasm_value_t value) {
  if (vm->operand_sp >= vm->operand_capacity) {
    printf("Operand stack overflow!\n");
    exit(1);
  }
  vm->operand_stack[vm->operand_sp++] = value;
}

// 弹出操作数栈
wasm_value_t pop_operand(wasm_vm_t *vm) {
  if (vm->operand_sp == 0) {
    printf("Operand stack underflow!\n");
    exit(1);
  }
  return vm->operand_stack[--vm->operand_sp];
}

// 创建新栈帧
stack_frame_t *create_frame(wasm_vm_t *vm, wasm_func_t *func,
                            uint32_t param_count) {
  stack_frame_t *frame = malloc(sizeof(stack_frame_t));
  frame->func = func;
  frame->pc = 0;
  frame->caller = vm->call_stack;

  // 分配局部变量空间（参数 + 局部变量）
  uint32_t total_locals = func->param_count + func->local_count;
  frame->locals = malloc(sizeof(wasm_value_t) * total_locals);

  // 关键步骤：从操作数栈弹出参数值，存入新栈帧的局部变量区域
  // 注意：参数是按逆序弹出的（因为栈是LIFO）
  for (int i = param_count - 1; i >= 0; i--) {
    wasm_value_t arg = pop_operand(vm);
    frame->locals[i] = arg;
    printf("DEBUG: 参数 %d 从操作数栈弹出，值 = %d\n", i, arg.i32);
  }

  return frame;
}

// 执行函数调用
void execute_call(wasm_vm_t *vm, uint32_t func_index) {
  if (func_index >= vm->func_count) {
    printf("Function index out of bounds: %d\n", func_index);
    return;
  }

  wasm_func_t *target_func = &vm->functions[func_index];
  printf("调用函数 %d，需要 %d 个参数\n", func_index, target_func->param_count);

  // 创建新栈帧
  stack_frame_t *new_frame =
      create_frame(vm, target_func, target_func->param_count);
  vm->call_stack = new_frame;

  printf("新栈帧创建完成，开始执行函数体...\n");
}

// 执行local.get指令
void execute_local_get(wasm_vm_t *vm, uint32_t local_index) {
  stack_frame_t *current_frame = vm->call_stack;
  if (local_index >=
      current_frame->func->param_count + current_frame->func->local_count) {
    printf("Local index out of bounds: %d\n", local_index);
    return;
  }

  wasm_value_t value = current_frame->locals[local_index];
  push_operand(vm, value);
  printf("DEBUG: local.get %d -> 值 %d 压入操作数栈\n", local_index, value.i32);
}

// 读取 LEB128 编码的 u32
uint32_t read_leb128_u32(uint8_t *data, uint32_t *offset) {
  uint32_t result = 0;
  uint32_t shift = 0;
  while (1) {
    uint8_t byte = data[(*offset)++];
    result |= (byte & 0x7F) << shift;
    if ((byte & 0x80) == 0)
      break;
    shift += 7;
  }
  return result;
}

// 读取 LEB128 编码的 i32
int32_t read_leb128_i32(uint8_t *data, uint32_t *offset) {
  int32_t result = 0;
  uint32_t shift = 0;
  uint8_t byte;
  do {
    byte = data[(*offset)++];
    result |= (byte & 0x7F) << shift;
    shift += 7;
  } while (byte & 0x80);
  // 符号扩展
  if (shift < 32 && (byte & 0x40)) {
    result |= (~0 << shift);
  }
  return result;
}

// 写入 LEB128 编码的 u32（返回写入的字节数）
uint32_t write_leb128_u32(uint8_t *buffer, uint32_t value) {
  uint32_t count = 0;
  do {
    uint8_t byte = value & 0x7F;
    value >>= 7;
    if (value != 0)
      byte |= 0x80;
    buffer[count++] = byte;
  } while (value != 0);
  return count;
}

// 写入 LEB128 编码的 i32（返回写入的字节数）
uint32_t write_leb128_i32(uint8_t *buffer, int32_t value) {
  uint32_t count = 0;
  int more = 1;
  while (more) {
    uint8_t byte = value & 0x7F;
    value >>= 7;
    if ((value == 0 && (byte & 0x40) == 0) || (value == -1 && (byte & 0x40) != 0)) {
      more = 0;
    } else {
      byte |= 0x80;
    }
    buffer[count++] = byte;
  }
  return count;
}

// 执行i32.const指令
void execute_i32_const(wasm_vm_t *vm, int32_t value) {
  wasm_value_t val;
  val.i32 = value;
  push_operand(vm, val);
}

// 执行i32.add指令
void execute_i32_add(wasm_vm_t *vm) {
  wasm_value_t b = pop_operand(vm);
  wasm_value_t a = pop_operand(vm);

  wasm_value_t result;
  result.i32 = a.i32 + b.i32;

  push_operand(vm, result);
}

// 执行i32.sub指令
void execute_i32_sub(wasm_vm_t *vm) {
  wasm_value_t b = pop_operand(vm);
  wasm_value_t a = pop_operand(vm);

  wasm_value_t result;
  result.i32 = a.i32 - b.i32;

  push_operand(vm, result);
}

// 执行local.tee指令
void execute_local_tee(wasm_vm_t *vm, uint32_t local_index) {
  stack_frame_t *current_frame = vm->call_stack;
  if (local_index >=
      current_frame->func->param_count + current_frame->func->local_count) {
    printf("Local index out of bounds: %d\n", local_index);
    return;
  }

  wasm_value_t value = vm->operand_stack[vm->operand_sp - 1]; // 不弹出
  current_frame->locals[local_index] = value;
}

// 执行global.get指令
void execute_global_get(wasm_vm_t *vm, uint32_t global_index) {
  if (global_index >= vm->global_count) {
    printf("Global index out of bounds: %d\n", global_index);
    return;
  }
  push_operand(vm, vm->globals[global_index]);
}

// 执行global.set指令
void execute_global_set(wasm_vm_t *vm, uint32_t global_index) {
  if (global_index >= vm->global_count) {
    printf("Global index out of bounds: %d\n", global_index);
    return;
  }
  vm->globals[global_index] = pop_operand(vm);
}

// 执行f32.store指令
void execute_f32_store(wasm_vm_t *vm, uint32_t align, uint32_t offset) {
  wasm_value_t value = pop_operand(vm);
  wasm_value_t addr_val = pop_operand(vm);
  uint32_t addr = addr_val.i32 + offset;

  if (addr + 4 > vm->memory_size) {
    printf("Memory access out of bounds: %d\n", addr);
    return;
  }

  memcpy(&vm->memory[addr], &value.f32, sizeof(float));
}

// 执行f32.load指令
void execute_f32_load(wasm_vm_t *vm, uint32_t align, uint32_t offset) {
  wasm_value_t addr_val = pop_operand(vm);
  uint32_t addr = addr_val.i32 + offset;

  if (addr + 4 > vm->memory_size) {
    printf("Memory access out of bounds: %d\n", addr);
    return;
  }

  wasm_value_t value;
  memcpy(&value.f32, &vm->memory[addr], sizeof(float));
  push_operand(vm, value);
}

// 执行f32.add指令
void execute_f32_add(wasm_vm_t *vm) {
  wasm_value_t b = pop_operand(vm);
  wasm_value_t a = pop_operand(vm);

  wasm_value_t result;
  result.f32 = a.f32 + b.f32;

  push_operand(vm, result);
}

// 主执行循环
void vm_execute(wasm_vm_t *vm, uint32_t start_func) {
  // 启动第一个函数
  execute_call(vm, start_func);

  while (vm->call_stack != NULL) {
    stack_frame_t *frame = vm->call_stack;
    wasm_func_t *func = frame->func;

    if (frame->pc >= func->code_length) {
      // 函数执行完毕
      printf("函数执行完毕，弹出栈帧\n");
      stack_frame_t *caller = frame->caller;
      free(frame->locals);
      free(frame);
      vm->call_stack = caller;
      continue;
    }

    uint8_t opcode = func->code[frame->pc++];

    switch (opcode) {
    case OP_LOCAL_GET: {
      uint32_t local_index = read_leb128_u32(func->code, &frame->pc);
      execute_local_get(vm, local_index);
      break;
    }
    case OP_LOCAL_TEE: {
      uint32_t local_index = read_leb128_u32(func->code, &frame->pc);
      execute_local_tee(vm, local_index);
      break;
    }
    case OP_GLOBAL_GET: {
      uint32_t global_index = read_leb128_u32(func->code, &frame->pc);
      execute_global_get(vm, global_index);
      break;
    }
    case OP_GLOBAL_SET: {
      uint32_t global_index = read_leb128_u32(func->code, &frame->pc);
      execute_global_set(vm, global_index);
      break;
    }
    case OP_I32_CONST: {
      int32_t value = read_leb128_i32(func->code, &frame->pc);
      execute_i32_const(vm, value);
      break;
    }
    case OP_I32_ADD: {
      execute_i32_add(vm);
      break;
    }
    case OP_I32_SUB: {
      execute_i32_sub(vm);
      break;
    }
    case OP_F32_STORE: {
      uint32_t align = read_leb128_u32(func->code, &frame->pc);
      uint32_t offset = read_leb128_u32(func->code, &frame->pc);
      execute_f32_store(vm, align, offset);
      break;
    }
    case OP_F32_LOAD: {
      uint32_t align = read_leb128_u32(func->code, &frame->pc);
      uint32_t offset = read_leb128_u32(func->code, &frame->pc);
      execute_f32_load(vm, align, offset);
      break;
    }
    case OP_F32_ADD: {
      execute_f32_add(vm);
      break;
    }
    case OP_CALL: {
      uint32_t func_index = read_leb128_u32(func->code, &frame->pc);
      execute_call(vm, func_index);
      break;
    }
    case OP_RETURN: {
      stack_frame_t *caller = frame->caller;
      free(frame->locals);
      free(frame);
      vm->call_stack = caller;
      break;
    }
    case OP_END: {
      stack_frame_t *caller = frame->caller;
      free(frame->locals);
      free(frame);
      vm->call_stack = caller;
      break;
    }
    default: {
      printf("未知操作码: 0x%02X at PC=%d\n", opcode, frame->pc - 1);
      return;
    }
    }
  }
}

// 演示函数：创建一个简单的加法函数
void demo_simple_add() {
  printf("=== 演示1：简单加法函数 ===\n");

  wasm_vm_t *vm = vm_create();

  // 设置函数表
  vm->func_count = 1;
  vm->functions = malloc(sizeof(wasm_func_t));

  // 定义加法函数：add(i32, i32) -> i32
  wasm_func_t *add_func = &vm->functions[0];
  add_func->param_count = 2;
  add_func->local_count = 0;

  // 函数体字节码：local.get 0; local.get 1; i32.add; return;
  uint8_t code[] = {OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_I32_ADD, OP_RETURN};
  add_func->code_length = sizeof(code);
  add_func->code = malloc(add_func->code_length);
  memcpy(add_func->code, code, add_func->code_length);

  // 准备参数：将5和3压入操作数栈
  wasm_value_t arg1, arg2;
  arg1.i32 = 5;
  arg2.i32 = 3;

  printf("将参数压入操作数栈: %d, %d\n", arg1.i32, arg2.i32);
  push_operand(vm, arg1);
  push_operand(vm, arg2);

  // 执行函数调用
  vm_execute(vm, 0);

  // 检查结果
  if (vm->operand_sp > 0) {
    wasm_value_t result = pop_operand(vm);
    printf("最终结果: %d + %d = %d\n", arg1.i32, arg2.i32, result.i32);
  }

  free(vm->operand_stack);
  free(vm->functions[0].code);
  free(vm->functions);
  free(vm);
}

// 演示函数调用函数
void demo_nested_calls() {
  printf("\n=== 演示2：嵌套函数调用 ===\n");

  wasm_vm_t *vm = vm_create();

  // 设置函数表：两个函数
  vm->func_count = 2;
  vm->functions = malloc(sizeof(wasm_func_t) * 2);

  // 函数0: double(i32) -> i32 (参数乘以2)
  vm->functions[0].param_count = 1;
  vm->functions[0].local_count = 0;
  uint8_t double_code[] = {OP_LOCAL_GET, 0,        OP_LOCAL_GET, 0,
                           OP_I32_ADD,   OP_RETURN};
  vm->functions[0].code_length = sizeof(double_code);
  vm->functions[0].code = malloc(vm->functions[0].code_length);
  memcpy(vm->functions[0].code, double_code, vm->functions[0].code_length);

  // 函数1: main() -> i32 (调用double(7))
  vm->functions[1].param_count = 0;
  vm->functions[1].local_count = 0;
  // main函数：i32.const 7; call 0; return
  uint8_t main_code[10];
  uint32_t pos = 0;
  main_code[pos++] = OP_I32_CONST;
  pos += write_leb128_i32(&main_code[pos], 7);
  main_code[pos++] = OP_CALL;
  pos += write_leb128_u32(&main_code[pos], 0);
  main_code[pos++] = OP_RETURN;
  vm->functions[1].code_length = pos;
  vm->functions[1].code = malloc(vm->functions[1].code_length);
  memcpy(vm->functions[1].code, main_code, vm->functions[1].code_length);

  // 为main函数准备参数（虽然它没有参数，但我们演示调用过程）
  printf("开始执行main函数...\n");
  vm_execute(vm, 1);
  
  // 检查结果
  if (vm->operand_sp > 0) {
    wasm_value_t result = pop_operand(vm);
    printf("最终结果: double(7) = %d\n", result.i32);
  }

  free(vm->operand_stack);
  free(vm->functions[0].code);
  free(vm->functions[1].code);
  free(vm->functions);
  free(vm);
}

// 执行 add.wasm 中的 v2_add 函数
void execute_add_wasm() {
  printf("\n=== 执行 add.wasm 中的 v2_add 函数 ===\n");

  wasm_vm_t *vm = vm_create();

  // 初始化全局变量（栈指针）
  vm->global_count = 1;
  vm->globals = malloc(sizeof(wasm_value_t));
  vm->globals[0].i32 = vm->memory_size; // 初始栈指针指向内存末尾

  // 设置函数表：3个函数
  vm->func_count = 3;
  vm->functions = malloc(sizeof(wasm_func_t) * 3);

  // 函数0: __wasm_call_ctors
  vm->functions[0].param_count = 0;
  vm->functions[0].local_count = 0;
  uint8_t func0_code[] = {OP_END};
  vm->functions[0].code_length = sizeof(func0_code);
  vm->functions[0].code = malloc(vm->functions[0].code_length);
  memcpy(vm->functions[0].code, func0_code, vm->functions[0].code_length);

  // 函数1: v2_make(float x, float y) -> void (通过内存返回)
  // local.get 0; local.get 2; f32.store 2 4; local.get 0; local.get 1; f32.store 2 0; end
  vm->functions[1].param_count = 3; // ptr, x, y
  vm->functions[1].local_count = 0;
  {
    uint8_t func1_code[20];
    uint32_t pos = 0;
    func1_code[pos++] = OP_LOCAL_GET;
    pos += write_leb128_u32(&func1_code[pos], 0);
    func1_code[pos++] = OP_LOCAL_GET;
    pos += write_leb128_u32(&func1_code[pos], 2);
    func1_code[pos++] = OP_F32_STORE;
    pos += write_leb128_u32(&func1_code[pos], 2); // align
    pos += write_leb128_u32(&func1_code[pos], 4); // offset
    func1_code[pos++] = OP_LOCAL_GET;
    pos += write_leb128_u32(&func1_code[pos], 0);
    func1_code[pos++] = OP_LOCAL_GET;
    pos += write_leb128_u32(&func1_code[pos], 1);
    func1_code[pos++] = OP_F32_STORE;
    pos += write_leb128_u32(&func1_code[pos], 2); // align
    pos += write_leb128_u32(&func1_code[pos], 0); // offset
    func1_code[pos++] = OP_END;
    vm->functions[1].code_length = pos;
    vm->functions[1].code = malloc(vm->functions[1].code_length);
    memcpy(vm->functions[1].code, func1_code, vm->functions[1].code_length);
  }

  // 函数2: v2_add(result_ptr, float x1, float y1, float x2, float y2) -> void
  // 基于 add.wat 的逻辑
  vm->functions[2].param_count = 5; // result_ptr, x1, y1, x2, y2
  vm->functions[2].local_count = 1; // local[5] for stack pointer
  uint8_t func2_code[200];
  uint32_t pos = 0;
  
  // 分配栈空间：global.get 0; i32.const 16; i32.sub; local.tee 5; global.set 0
  func2_code[pos++] = OP_GLOBAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 0);
  func2_code[pos++] = OP_I32_CONST;
  pos += write_leb128_i32(&func2_code[pos], 16);
  func2_code[pos++] = OP_I32_SUB;
  func2_code[pos++] = OP_LOCAL_TEE;
  pos += write_leb128_u32(&func2_code[pos], 5);
  func2_code[pos++] = OP_GLOBAL_SET;
  pos += write_leb128_u32(&func2_code[pos], 0);
  
  // 调用 v2_make(ptr+8, y1, y2)
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 5);
  func2_code[pos++] = OP_I32_CONST;
  pos += write_leb128_i32(&func2_code[pos], 8);
  func2_code[pos++] = OP_I32_ADD;
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 1);
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 3);
  func2_code[pos++] = OP_CALL;
  pos += write_leb128_u32(&func2_code[pos], 1);
  
  // 调用 v2_make(ptr, x1, x2)
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 5);
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 0);
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 2);
  func2_code[pos++] = OP_CALL;
  pos += write_leb128_u32(&func2_code[pos], 1);
  
  // 计算 a.x + b.x 和 a.y + b.y，然后调用 v2_make
  // local.get 0 (result_ptr)
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 0);
  // local.get 5; f32.load 2 8 (b.x)
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 5);
  func2_code[pos++] = OP_F32_LOAD;
  pos += write_leb128_u32(&func2_code[pos], 2); // align
  pos += write_leb128_u32(&func2_code[pos], 8); // offset
  // local.get 5; f32.load 2 0 (a.x)
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 5);
  func2_code[pos++] = OP_F32_LOAD;
  pos += write_leb128_u32(&func2_code[pos], 2); // align
  pos += write_leb128_u32(&func2_code[pos], 0); // offset
  // f32.add (sum_x)
  func2_code[pos++] = OP_F32_ADD;
  // local.get 5; f32.load 2 12 (b.y)
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 5);
  func2_code[pos++] = OP_F32_LOAD;
  pos += write_leb128_u32(&func2_code[pos], 2); // align
  pos += write_leb128_u32(&func2_code[pos], 12); // offset
  // local.get 5; f32.load 2 4 (a.y)
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 5);
  func2_code[pos++] = OP_F32_LOAD;
  pos += write_leb128_u32(&func2_code[pos], 2); // align
  pos += write_leb128_u32(&func2_code[pos], 4); // offset
  // f32.add (sum_y)
  func2_code[pos++] = OP_F32_ADD;
  // call 1 (v2_make(result_ptr, sum_x, sum_y))
  func2_code[pos++] = OP_CALL;
  pos += write_leb128_u32(&func2_code[pos], 1);
  
  // 恢复栈指针：local.get 5; i32.const 16; i32.add; global.set 0
  func2_code[pos++] = OP_LOCAL_GET;
  pos += write_leb128_u32(&func2_code[pos], 5);
  func2_code[pos++] = OP_I32_CONST;
  pos += write_leb128_i32(&func2_code[pos], 16);
  func2_code[pos++] = OP_I32_ADD;
  func2_code[pos++] = OP_GLOBAL_SET;
  pos += write_leb128_u32(&func2_code[pos], 0);
  func2_code[pos++] = OP_END;
  
  vm->functions[2].code_length = pos;
  vm->functions[2].code = malloc(vm->functions[2].code_length);
  memcpy(vm->functions[2].code, func2_code, vm->functions[2].code_length);

  // 准备参数：v2_add(result_ptr, 1.0, 2.0, 3.0, 4.0)
  // 在内存中分配结果空间
  uint32_t result_ptr = 0; // 结果存储在内存地址 0
  wasm_value_t result_ptr_val, x1, y1, x2, y2;
  result_ptr_val.i32 = result_ptr;
  x1.f32 = 1.0f;
  y1.f32 = 2.0f;
  x2.f32 = 3.0f;
  y2.f32 = 4.0f;

  printf("调用 v2_add(result_ptr=%d, %.1f, %.1f, %.1f, %.1f)\n", result_ptr,
         x1.f32, y1.f32, x2.f32, y2.f32);

  // 压入参数（注意顺序：result_ptr, x1, y1, x2, y2）
  push_operand(vm, result_ptr_val);
  push_operand(vm, x1);
  push_operand(vm, y1);
  push_operand(vm, x2);
  push_operand(vm, y2);

  // 执行函数
  vm_execute(vm, 2);

  // 读取结果
  float result_x, result_y;
  memcpy(&result_x, &vm->memory[result_ptr], sizeof(float));
  memcpy(&result_y, &vm->memory[result_ptr + 4], sizeof(float));
  printf("结果: v2(%.1f, %.1f)\n", result_x, result_y);
  printf("预期: v2(%.1f, %.1f)\n", x1.f32 + x2.f32, y1.f32 + y2.f32);

  // 清理
  free(vm->operand_stack);
  free(vm->functions[0].code);
  free(vm->functions[1].code);
  free(vm->functions[2].code);
  free(vm->functions);
  free(vm->globals);
  free(vm->memory);
  free(vm);
}

int main() {
  // demo_simple_add();
  // demo_nested_calls();
  execute_add_wasm();
  return 0;
}