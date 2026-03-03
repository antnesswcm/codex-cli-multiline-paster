# codex-cli-multiline-paster

命令短名称：`cxpaste`

## 作用

解决 Codex-cli 的核心痛点：**多行内容不能直接粘贴**。
避免手动粘贴时的错误运行、丢行、格式错乱和重复操作。

## 用法

### 1. 下载

[从releases下载](https://github.com/antnesswcm/codex-cli-multiline-paster/releases/)

将以下文件放在同一目录：
- `cxpaste.exe`
- `cxpaste.ini`

### 2. 配置环境变量（用于 Codex `Ctrl+G` 快捷键触发）

在windows高级设置中配置环境变量 `VISUAL` 或者 `EDITOR` 为程序路径

> 注意 路径使用英文引号包裹，避免路径含空格照成的错误:Failed to open editor: 系统找不到指定的文件。 (os error 2)

```
VISUAL = "D:\MyProgarm\cxpaste.exe"
或者
EDITOR = "D:\MyProgarm\cxpaste.exe"
```

说明：
- `VISUAL` 优先，未设置时使用 `EDITOR`

### 3. 在 Codex 中使用

复制需要粘贴的文本，在codex中按 `Ctrl+G` 



帮助命令：

```bash
cxpaste -h
cxpaste --help
```

默认读取当前目录 `cxpaste.ini`。常用配置示例：

```ini
[write]
mode=append            ; append / overwrite 写入模式，追加或覆盖

[append]
trim_existing=false    ; 是否修剪原数据（codex输入框已存在内容）的首尾空行
trim_incoming=true     ; 是否修剪新数据（即将追加的内容）的首尾空行
join_with=none         ; 文本连接方式(无，换行，空行(两个换行)) none / single_newline / double_newline

[overwrite]
trim_content=true      ; 是否修剪新数据（即将覆盖的内容）的首尾空行

```

说明:

程序有2种模式

1. 追加模式

   codex输入框已有文本时，将剪贴板的文本追加在后面

2. 覆盖模式

   直接用剪贴板的文本覆盖codex输入框



- [append] 在追加模式下生效的配置
  - trim_existing、trim_incoming 参数控制追加模式中，对codex原始文本和追加的文本的空行净化
  - join_with 参数控制codex原始文本和追加的文本的直接的连接方式，是否需要添加换行或者2个换行，默认直接接在后面
- [overwrite] 在覆盖模式下生效的配置
  - trim_content 参数控制新的文本是否净化首尾空行

## 运行平台

- 仅支持 Windows (目前只测试了win10，终端为 windows Terminal，SHELL为 PowerShell 7)
- 依赖 Windows 剪贴板与配置读取 API（如 `CF_UNICODETEXT`、`GetPrivateProfileStringW`）

## 构建

```bash
gcc -Wall -Wextra -O2 -municode -o cxpaste.exe cxpaste.c
```
