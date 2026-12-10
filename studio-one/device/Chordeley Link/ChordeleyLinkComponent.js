// Chordeley Link：合図が来たら、受け渡し用フォルダの request.json を確認して「Chordeley Write」を実行する
// 注意：ここから例外を外に出すと Studio One にエラーの小窓が出るので、必ず受け止める
include_file("resource://com.presonus.musicdevices/sdk/controlsurfacecomponent.js");

var CHORDELEY_MAILBOX = "file:///C:/Users/Public/Chordeley/mailbox/";
var CHORDELEY_COMMAND = "Chordeley Write";

function chordeleyUrl(name) { return Host.Url(CHORDELEY_MAILBOX + name); }

function chordeleyRead(name) {
	var f = null;
	try {
		if (!Host.IO.File(chordeleyUrl(name)).exists()) return null;
		f = Host.IO.openTextFile(chordeleyUrl(name), "utf-8");
		if (!f) return null;
		var text = f.readLine();
		return typeof text === "string" && text ? JSON.parse(text.replace(/^\uFEFF/, "")) : null;
	} catch (e) { return null; }
	finally { try { if (f) f.close(); } catch (e2) {} }
}

function chordeleyWrite(name, value) {
	var f = null;
	try {
		f = Host.IO.createTextFile(chordeleyUrl(name), "utf-8");
		if (!f) return;
		f.writeString(JSON.stringify(value) + "\n");
	} catch (e) {}
	finally { try { if (f) f.close(); } catch (e2) {} }
}

class ChordeleyLinkComponent extends PreSonus.ControlSurfaceComponent {
	onInit(hostComponent) {
		super.onInit(hostComponent);
		this.tickParam = hostComponent.paramList.addParam("chordeleyTick");
		this.lastId = null;
	}

	paramChanged(param) {
		if (param === this.tickParam) {
			try { this.ring(); }
			catch (e) { try { Host.Console.writeLine("Chordeley Link: " + e); } catch (e2) {} }
			return;
		}
		super.paramChanged(param);
	}

	// 合図1回につき、まだ処理していない依頼だけを実行する（同じ合図が2回届いても1回だけ書く）
	ring() {
		var req = chordeleyRead("request.json");
		if (!req || !req.id || req.id === this.lastId) return;
		var done = chordeleyRead("result.json");
		if (done && done.id === req.id) { this.lastId = req.id; return; }
		this.lastId = req.id;

		var cmds = Host.GUI.Commands;
		if (!cmds.findCommand("Track", CHORDELEY_COMMAND)) {
			chordeleyWrite("result.json", { id: req.id, ok: false,
				message: "Studio One に「Chordeley Write」が入っていません（Chordeley.package を入れて Studio One を再起動）" });
			return;
		}
		var executed = cmds.interpretCommand("Track", CHORDELEY_COMMAND);
		done = chordeleyRead("result.json");
		if (!executed && !(done && done.id === req.id)) {
			chordeleyWrite("result.json", { id: req.id, ok: false,
				message: "書き込みを実行できませんでした（曲を開いているか確認）" });
		}
	}
}

function createChordeleyLinkComponent() {
	return new ChordeleyLinkComponent();
}
