"""生成 PasteOrbit 极简 iOS 快捷指令模板（HTTP + Token，按 Wi-Fi 自动切换多台电脑）。"""

import plistlib
import uuid
from pathlib import Path

HERE = Path(__file__).resolve().parent
CONFIG_PATH = "PasteOrbit.json"


def attachment(value):
    return {"WFSerializationType": "WFTextTokenAttachment", "Value": value}


def variable(name):
    return attachment({"Type": "Variable", "VariableName": name})


def text(*parts):
    value, ranges = "", {}
    for part in parts:
        if isinstance(part, dict):
            offset = len(value.encode("utf-16-le")) // 2
            ranges[f"{{{offset}, 1}}"] = part["Value"]
            value += "\ufffc"
        else:
            value += part
    return {
        "WFSerializationType": "WFTextTokenString",
        "Value": {
            "string": value,
            "attachmentsByRange": ranges,
        },
    }


class Workflow:
    def __init__(self, namespace):
        self.namespace = namespace
        self.actions = []
        self.groups = []

    def add(self, name, **parameters):
        identifier = str(uuid.uuid5(uuid.NAMESPACE_URL, f"PasteOrbit/{self.namespace}/{len(self.actions)}")).upper()
        parameters["UUID"] = identifier
        self.actions.append({
            "WFWorkflowActionIdentifier": "is.workflow.actions." + name,
            "WFWorkflowActionParameters": parameters,
        })
        return attachment({"Type": "ActionOutput", "OutputUUID": identifier, "OutputName": name})

    def assign(self, name, value):
        self.add("setvariable", WFVariableName=name, WFInput=value)
        return variable(name)

    def condition(self, value, code):
        group = str(uuid.uuid5(uuid.NAMESPACE_URL, f"PasteOrbit/{self.namespace}/cond/{len(self.actions)}")).upper()
        self.groups.append(("conditional", group))
        self.add("conditional", GroupingIdentifier=group, WFControlFlowMode=0,
                 WFInput={"Type": "Variable", "Variable": value}, WFCondition=code)

    def repeat_each(self, value):
        group = str(uuid.uuid5(uuid.NAMESPACE_URL, f"PasteOrbit/{self.namespace}/repeat/{len(self.actions)}")).upper()
        self.groups.append(("repeat.each", group))
        self.add("repeat.each", GroupingIdentifier=group, WFControlFlowMode=0, WFInput=value)
        return variable("Repeat Item")

    def end(self):
        name, group = self.groups.pop()
        self.add(name, GroupingIdentifier=group, WFControlFlowMode=2)

    def require(self, value, message):
        self.condition(value, 101)
        self.add("alert", WFAlertActionTitle="PasteOrbit", WFAlertActionMessage=message,
                 WFAlertActionCancelButtonShown=False)
        self.add("exit")
        self.end()

    def get_key(self, dictionary_val, key):
        return self.add("getvalueforkey", WFInput=dictionary_val, WFDictionaryKey=text(key))

    def load_device_for_wifi(self):
        wifi = self.assign("wifiName", self.add("getwifi", WFNetworkDetailsNetwork="Wi-Fi",
                                                WFWiFiDetail="Network Name"))
        self.require(wifi, "请先连接与电脑相同的 Wi-Fi。")
        config_file = self.add("documentpicker.open", WFFileStorageService="iCloud Drive",
                               WFShowFilePicker=False, WFGetFilePath=CONFIG_PATH,
                               WFFileErrorIfNotFound=False)
        self.require(config_file, "尚未配对电脑，请先在 PasteOrbit 设置页扫描「快捷指令配对码」。")
        all_devices = self.add("detect.dictionary", WFInput=config_file)
        device_raw = self.assign("deviceEntry", self.get_key(all_devices, wifi))
        self.require(device_raw, text("当前 Wi-Fi（", wifi, "）未配对电脑，请先扫描该电脑的「快捷指令配对码」。"))
        device = self.add("detect.dictionary", WFInput=device_raw)
        endpoint = self.assign("endpoint", self.get_key(device, "endpoint"))
        token = self.assign("token", self.get_key(device, "token"))
        host = self.assign("host", self.get_key(device, "host"))
        self.require(endpoint, "配对配置缺少电脑地址，请重新扫码配对。")
        self.require(token, "配对配置缺少访问密钥，请重新扫码配对。")
        return host, endpoint, token


def make_shortcut(actions, types=None, color=463140863, glyph=59511, has_input=False):
    return {
        "WFWorkflowActions": actions,
        "WFWorkflowClientVersion": "3036.0.4.2",
        "WFWorkflowHasOutputFallback": False,
        "WFWorkflowHasShortcutInputVariables": has_input,
        "WFWorkflowIcon": {
            "WFWorkflowIconGlyphNumber": glyph,
            "WFWorkflowIconStartColor": color,
        },
        "WFWorkflowImportQuestions": [],
        "WFWorkflowInputContentItemClasses": [
            "WFStringContentItem",
            "WFURLContentItem",
            "WFImageContentItem",
            "WFPhotoMediaContentItem",
            "WFPDFContentItem",
            "WFGenericFileContentItem",
            "WFRichTextContentItem",
            "WFArticleContentItem",
            "WFWebPageContentItem",
            "WFAVAssetContentItem",
        ],
        "WFWorkflowMinimumClientVersion": 900,
        "WFWorkflowMinimumClientVersionString": "900",
        "WFWorkflowOutputContentItemClasses": [],
        "WFWorkflowTypes": types or [],
    }


def build_pair():
    flow = Workflow("pair")
    incoming = flow.assign("pairInput", attachment({"Type": "ExtensionInput"}))
    flow.require(incoming, "请直接用 iPhone 相机扫描 PasteOrbit 设置页的「快捷指令配对码」。")
    parsed = flow.add("detect.dictionary", WFInput=incoming)
    host = flow.assign("host", flow.get_key(parsed, "host"))
    endpoint = flow.assign("endpoint", flow.get_key(parsed, "endpoint"))
    token = flow.assign("token", flow.get_key(parsed, "token"))
    flow.require(endpoint, "二维码内容无效（缺少 endpoint）。")
    flow.require(token, "二维码内容无效（缺少 token）。")
    wifi = flow.assign("wifiName", flow.add("getwifi", WFNetworkDetailsNetwork="Wi-Fi",
                                            WFWiFiDetail="Network Name"))
    flow.require(wifi, "请先连接到与电脑相同的 Wi-Fi 后再扫码配对。")
    existing = flow.add("documentpicker.open", WFFileStorageService="iCloud Drive",
                        WFShowFilePicker=False, WFGetFilePath=CONFIG_PATH,
                        WFFileErrorIfNotFound=False)
    devices = flow.add("detect.dictionary", WFInput=existing)
    updated = flow.add("setvalueforkey", WFDictionary=devices,
                       WFDictionaryKey=text(wifi), WFDictionaryValue=text(incoming))
    flow.add("documentpicker.save", WFInput=updated, WFFileStorageService="iCloud Drive",
             WFAskWhereToSave=False, WFFileDestinationPath=CONFIG_PATH, WFSaveFileOverwrite=True)
    flow.add("notification", WFNotificationActionTitle="PasteOrbit",
             WFNotificationActionBody=text("已保存 ", host, "（Wi-Fi：", wifi, "）"),
             WFNotificationActionSound=False)
    assert not flow.groups
    return make_shortcut(flow.actions, types=[], has_input=True)


def build_send():
    flow = Workflow("send")
    payload = flow.assign("payload", attachment({"Type": "ExtensionInput"}))
    flow.condition(payload, 101)
    flow.assign("payload", flow.add("getclipboard"))
    flow.end()
    flow.require(payload, "没有可发送的内容，请先复制或从共享菜单触发。")
    host, endpoint, token = flow.load_device_for_wifi()
    item = flow.repeat_each(payload)
    flow.add("downloadurl", WFURL=text(endpoint, "/api/send?token=", token),
             WFHTTPMethod="POST", WFHTTPBodyType="File", WFRequestVariable=item)
    flow.end()
    flow.add("notification", WFNotificationActionTitle="PasteOrbit",
             WFNotificationActionBody=text("已添加到 ", host, " 剪贴板"),
             WFNotificationActionSound=False)
    assert not flow.groups
    return make_shortcut(flow.actions, types=["ActionExtension", "NCWidget"], has_input=True)


def build_pull():
    flow = Workflow("pull")
    host, endpoint, token = flow.load_device_for_wifi()
    content = flow.add("downloadurl", WFURL=text(endpoint, "/api/latest?raw=1&token=", token),
                       WFHTTPMethod="GET")
    flow.require(content, "电脑剪贴板历史为空或无法连接。")
    flow.add("setclipboard", WFInput=content)
    flow.add("notification", WFNotificationActionTitle="PasteOrbit",
             WFNotificationActionBody=text("已从 ", host, " 拉取到剪贴板"),
             WFNotificationActionSound=False)
    assert not flow.groups
    return make_shortcut(flow.actions, types=["NCWidget"], has_input=False)


def main():
    outputs = {
        "PasteOrbitPair.plist": build_pair(),
        "发到贴环.plist": build_send(),
        "从贴环拉取.plist": build_pull(),
    }
    for filename, data in outputs.items():
        path = HERE / filename
        path.write_bytes(plistlib.dumps(data, sort_keys=False))
        print(f"Generated: {path}")


if __name__ == "__main__":
    main()
