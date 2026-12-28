// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

"use strict";

const $ = (id) => document.getElementById(id);

const LANGUAGES = {
	"zh-CN": "简体中文", "zh-TW": "繁体中文", "en": "英语", "ja": "日语", "ko": "韩语", "ru": "俄语", "de": "德语",
	"fr": "法语", "es": "西班牙语", "pt-BR": "葡萄牙语（巴西）", "it": "意大利语", "vi": "越南语", "id": "印尼语", "hi": "印地语",
};
const PROVIDER_NAMES = { qwen: "通义千问 LiveTranslate", custom: "自建服务（兼容 OpenAI Realtime）" };
const PROVIDER_HINTS = {
	custom: "适用于 vLLM-Omni、LocalAI、Speaches 等提供 /v1/realtime 的开源服务",
	qwen: "使用国际站的 Key 时，把域名换成 dashscope-intl.aliyuncs.com",
};
const STATES = { idle: "未开始", connecting: "正在连接翻译服务", running: "翻译中", error: "已停止" };
const MAX_CAPTIONS = 300;

let state = null;
let status = null;
/// Mumble doesn't remember the models that the service offers
let needsModels = true;
const captions = new Map();

/* Connection to Mumble */

// Mumble passes the token in the fragment, which browsers never send
if (location.hash.length > 1) {
	localStorage.setItem("token", location.hash.slice(1));
	history.replaceState(null, "", "/");
}
const token = localStorage.getItem("token") || "";

async function request(method, path, body) {
	const response = await fetch("/api/" + path, {
		method,
		headers: { "X-Mumble-Token": token, "Content-Type": "application/json" },
		body: body && JSON.stringify(body),
	});
	if (!response.ok) {
		throw new Error(String(response.status));
	}
	return response;
}

/// The new state arrives as an event
async function post(path, body = {}) {
	try {
		await request("POST", path, body);
	} catch {
		showDisconnected();
	}
}

async function listen() {
	needsModels = true;
	try {
		const reader = (await request("GET", "events")).body.pipeThrough(new TextDecoderStream()).getReader();
		let buffer = "";
		for (;;) {
			const { value, done } = await reader.read();
			if (done) {
				break;
			}
			buffer += value;
			const events = buffer.split("\n\n");
			buffer = events.pop();
			events.forEach((event) => handleEvent(JSON.parse(event.slice("data: ".length))));
		}
	} catch (error) {
		if (error.message === "401") {
			showDisconnected("这个页面的授权已失效，请在 Mumble 里重新点「实时翻译」打开");
			return;
		}
	}
	showDisconnected();
	setTimeout(listen, 2000);
}

function handleEvent(event) {
	switch (event.type) {
		case "state": applyState(event); break;
		case "status": applyStatus(event); break;
		case "statistics": renderStatistics(event); break;
		case "caption": updateCaption(event.caption); break;
		case "audio": handleAudio(event); break;
	}
}

function showDisconnected(message = "和 Mumble 的连接断开了，Mumble 重新运行后会自动恢复") {
	status = null;
	microphone.render();
	$("status").dataset.state = "error";
	$("status-text").textContent = "未连接";
	showNotice(message, true);
}

/* Status */

function showNotice(text, isError = false) {
	$("notice").hidden = !text;
	$("notice").textContent = text;
	$("notice").classList.toggle("error", isError);
}

function applyStatus(next) {
	const wasCapturing = status && status.capturing;
	status = next;
	if (status.capturing && !wasCapturing) {
		player.stop();
	} else if (!status.capturing && wasCapturing) {
		player.play();
	}
	const active = status.state === "connecting" || status.state === "running";

	$("status").dataset.state = status.state;
	$("status-text").textContent = status.state === "running" && status.speaking.length
		? `${status.speaking.filter(Boolean).join("、")} 正在说话`
		: STATES[status.state];

	$("run").textContent = active ? "停止翻译" : "开始翻译";
	$("run").classList.toggle("primary", !active);
	$("run").classList.toggle("stop", active);

	if (status.message) {
		showNotice(status.message, status.state === "error");
	} else if (active && !status.connected) {
		showNotice("Mumble 还没有连接服务器，连上后会自动开始翻译");
	} else if (active && status.deafened) {
		showNotice("你在 Mumble 里关闭了扬声器，服务器不会把语音发给你，所以没有内容可以翻译");
	} else {
		showNotice("");
	}
	renderEmpty();
	microphone.render();
}

function renderStatistics(statistics) {
	const seconds = Math.round(statistics.seconds);
	const parts = [`本次已翻译 ${Math.floor(seconds / 60)} 分 ${seconds % 60} 秒语音`];
	if (statistics.hasPrice) {
		parts.push(`约 $${statistics.cost.toFixed(3)}（按标价估算）`);
	}
	if (statistics.skipped) {
		parts.push(`跳过 ${statistics.skipped} 段来不及翻译的语音`);
	}
	$("statistics").textContent = parts.join("，");
}

function renderEmpty() {
	$("empty").hidden = $("captions").childElementCount > 0;
	const provider = state && currentProvider();
	const needsKey = provider && provider.needsKey && !settings().hasKey;
	$("empty-text").textContent = needsKey
		? "在右侧填写 API Key，再点「开始翻译」。频道里有人说话时，译文会显示在这里。"
		: status && status.state === "running"
			? "正在听。频道里有人说话时，译文会显示在这里。"
			: "点「开始翻译」后，频道里有人说话时，译文会显示在这里。";
}

/* Settings */

const currentProvider = () => state.available.find((provider) => provider.id === state.config.provider);
const settings = () => state.config.providers[state.config.provider] || {};

function fillSelect(element, options, value) {
	element.replaceChildren(...Object.entries(options).map(([key, label]) => new Option(label, key)));
	element.value = value;
}

/// Doesn't touch the field that is being edited
function setValue(id, value) {
	if (document.activeElement !== $(id)) {
		$(id).value = value;
	}
}

function applyState(next) {
	const hadTerms = state && state.config.eveTerms;
	state = next;
	const { config, capabilities } = state;
	const provider = currentProvider();

	fillSelect($("provider"), Object.fromEntries(
		state.available.map(({ id, name }) => [id, PROVIDER_NAMES[id] || name])), config.provider);
	setValue("api-key", "");
	$("api-key").placeholder = settings().hasKey ? "已保存，输入新的可以替换" : "";
	$("key-hint").textContent = provider.needsKey ? "只保存在这台电脑上" : "服务不需要验证时可以留空";
	$("key-url").hidden = !provider.keyUrl;
	$("key-url").href = provider.keyUrl;
	$("clear-key").hidden = !settings().hasKey;

	renderModels();
	$("model-hint").textContent = capabilities.bidirectional
		? "对话模型：支持双向翻译，说完一句再出译文"
		: "同传模型：边听边译，只支持单向翻译";

	fillSelect($("myLanguage"), LANGUAGES, config.myLanguage);
	fillSelect($("otherLanguage"), LANGUAGES, config.otherLanguage);
	$("language-hint").hidden = capabilities.regions
		|| (config.direction === "toOther" ? config.otherLanguage : config.myLanguage) !== "zh-TW";
	renderDirection();

	$("wantAudio").checked = config.wantAudio;
	$("audio-hint").textContent = capabilities.textOnly
		? "关闭时只生成文字，费用更低" : "这个模型总会生成语音，关闭只是不播放";
	$("startWithClient").checked = config.startWithClient;
	$("hideSame").checked = localStorage.getItem("hideSame") === "1";

	setValue("baseUrl", settings().baseUrl || "");
	$("baseUrl").placeholder = provider.baseUrl;
	$("url-hint").textContent = PROVIDER_HINTS[provider.id] || "留空时使用官方地址";
	$("beta-field").hidden = provider.id !== "custom";
	$("betaFormat").checked = Boolean(settings().betaFormat);
	$("voice-field").hidden = !capabilities.voice;
	setValue("voice", settings().voice || "");
	fillSelect($("speakLanguage"), LANGUAGES, config.speakLanguage);
	$("speak-hint").textContent = "只在这里翻译，按住期间不会发到频道"
		+ (state.ownModel === state.model ? "" : `。为了更准，这里改用 ${state.ownModel}`);
	$("lanes").value = config.lanes;
	$("threshold").value = config.threshold;

	$("eveTerms").checked = config.eveTerms;
	$("terms-hint").textContent = capabilities.glossary
		? "翻译时采用，并在字幕里标出" : "这个模型不接受术语表，只在字幕里标出";
	setValue("customTerms", config.customTerms);
	if (config.eveTerms !== hadTerms) {
		glossary.load(config.eveTerms);
	}

	const known = new Set(state.captions.map((caption) => caption.id));
	[...captions.keys()].filter((id) => !known.has(id)).forEach(removeCaption);
	state.captions.forEach(updateCaption);

	renderStatistics(state.statistics);
	applyStatus(state.status);
	if (needsModels) {
		needsModels = false;
		fetchModels();
	}
}

/// The models that the service reported or, if they are unknown, the usual ones
function renderModels() {
	const models = new Set(state.models.length ? state.models : currentProvider().models);
	models.add(state.model);
	const isCustom = !$("custom-model-field").hidden;
	// Replacing the options would close the list while the user is choosing
	const content = JSON.stringify([...models, state.config.provider, state.model, isCustom]);
	if (content === $("model").dataset.content) {
		return;
	}
	$("model").dataset.content = content;

	// Self-hosted models are always instructed like a conversation
	const isTranslator = (model) => state.config.provider !== "custom" && model.includes("translate");
	const group = (label, translators) => {
		const element = document.createElement("optgroup");
		element.label = label;
		element.append(...[...models].filter((model) => isTranslator(model) === translators)
			.map((model) => new Option(model)));
		return element;
	};
	$("model").replaceChildren(
		...[group("同传：边听边译", true), group("对话：可双向互译", false)].filter((element) => element.childElementCount),
		new Option("手动填写…", ""));
	$("model").value = isCustom ? "" : state.model;
}

function renderDirection() {
	const { config, capabilities } = state;
	const options = {
		toMine: `译成${LANGUAGES[config.myLanguage] || config.myLanguage}`,
		both: "双向互译",
		toOther: `译成${LANGUAGES[config.otherLanguage] || config.otherLanguage}`,
	};
	$("direction").replaceChildren(...Object.entries(options).map(([value, label]) => {
		const button = document.createElement("button");
		button.type = "button";
		button.textContent = label;
		button.setAttribute("role", "radio");
		button.setAttribute("aria-checked", config.direction === value);
		if (value === "both" && !capabilities.bidirectional) {
			button.disabled = true;
			button.title = "当前是同传模型，只支持单向翻译。换成对话模型后可以双向互译。";
		}
		button.addEventListener("click", () => post("config", { direction: value }));
		return button;
	}));
}

/// Settings that are stored separately for each provider
const postSettings = (changes) => post("config", { settings: { provider: state.config.provider, ...changes } });

const fetchModels = () => post("models");
$("provider").addEventListener("change", async (event) => {
	$("custom-model-field").hidden = true;
	await post("config", { provider: event.target.value });
	fetchModels();
});
$("model").addEventListener("change", (event) => {
	$("custom-model-field").hidden = event.target.value !== "";
	if (event.target.value) {
		postSettings({ model: event.target.value });
	} else {
		$("custom-model").value = "";
		$("custom-model").focus();
	}
});
$("custom-model").addEventListener("change", (event) => {
	if (event.target.value.trim()) {
		$("custom-model-field").hidden = true;
		postSettings({ model: event.target.value });
	}
});
$("api-key").addEventListener("change", (event) => {
	if (event.target.value.trim()) {
		const apiKey = event.target.value;
		event.target.value = "";
		postSettings({ apiKey }).then(fetchModels);
	}
});
$("clear-key").addEventListener("click", () => postSettings({ apiKey: "" }));
$("baseUrl").addEventListener("change", (event) => postSettings({ baseUrl: event.target.value }).then(fetchModels));
$("voice").addEventListener("change", (event) => postSettings({ voice: event.target.value }));
$("betaFormat").addEventListener("change", (event) => postSettings({ betaFormat: event.target.checked }));
for (const id of ["myLanguage", "otherLanguage", "customTerms", "speakLanguage"]) {
	$(id).addEventListener("change", (event) => post("config", { [id]: event.target.value }));
}
for (const id of ["lanes", "threshold"]) {
	$(id).addEventListener("change", (event) => post("config", { [id]: Number(event.target.value) }));
}
for (const id of ["wantAudio", "eveTerms", "startWithClient"]) {
	$(id).addEventListener("change", (event) => post("config", { [id]: event.target.checked }));
}
$("hideSame").addEventListener("change", (event) => {
	localStorage.setItem("hideSame", event.target.checked ? "1" : "0");
	captions.forEach(renderCaption);
	regroup();
});
$("settings").addEventListener("submit", (event) => event.preventDefault());

/* Captions */

/// Whether the text is written in the script of the given language. Only tells apart Chinese and English.
function isWrittenIn(text, language) {
	const letters = text.match(/\p{L}/gu) || [];
	const han = text.match(/\p{Script=Han}/gu) || [];
	const latin = text.match(/\p{Script=Latin}/gu) || [];
	if (!letters.length) {
		return false;
	}
	if (language.startsWith("zh")) {
		return han.length / letters.length >= 0.5;
	}
	return language === "en" && latin.length === letters.length && han.length === 0;
}

function updateCaption(caption) {
	const old = captions.get(caption.id);
	if (caption.final && !caption.source.trim() && !caption.target.trim()) {
		removeCaption(caption.id);
		renderEmpty();
		return;
	}

	const entry = old || createCaption(caption);
	if (entry.caption.final && !caption.final) {
		// Is being translated once more
		player.finish(entry.replay);
		entry.previous = { target: entry.caption.target, chunks: entry.chunks };
		entry.chunks = [];
		entry.replay = null;
	}
	entry.caption = caption;
	if (caption.final && entry.previous) {
		// If the translation failed, the previous one has been restored
		if (caption.target === entry.previous.target && !entry.chunks.length) {
			entry.chunks = entry.previous.chunks;
		}
		entry.previous = null;
	}
	renderCaption(entry);
	if (!old) {
		captions.set(caption.id, entry);
		$("captions").append(entry.element);
		if (captions.size > MAX_CAPTIONS) {
			removeCaption(captions.keys().next().value);
		}
		regroup();
		renderEmpty();
	}
	if (caption.final) {
		player.complete(caption.id);
		player.finish(entry.replay);
	}
	followLatest();
	floating.render();
}

function removeCaption(id) {
	const entry = captions.get(id);
	if (entry) {
		entry.element.remove();
		captions.delete(id);
		player.complete(id);
		player.finish(entry.replay);
		regroup();
	}
}

function createCaption(caption) {
	const element = document.createElement("li");
	element.className = "caption";
	const speaker = document.createElement("div");
	speaker.className = "caption-speaker";
	const name = document.createElement("b");
	if (caption.own) {
		name.textContent = `我说，译成${LANGUAGES[caption.language] || caption.language}`;
	} else {
		name.textContent = name.title = caption.speaker || "已离开的用户";
		name.className = `speaker-${speakerColor(caption.speaker)}`;
	}
	const time = document.createElement("time");
	time.textContent = new Date(caption.start).toLocaleTimeString("zh-CN", { hour12: false });
	speaker.append(name, time);

	const text = document.createElement("div");
	const target = document.createElement("p");
	target.className = "caption-target";
	const source = document.createElement("p");
	source.className = "caption-source";
	text.append(target, source);
	element.append(speaker, text);
	const entry = { element, target, source, caption, chunks: [] };
	if (caption.own) {
		element.classList.add("own");
		text.append(createTools(entry));
	}
	return entry;
}

function createTools(entry) {
	const tools = document.createElement("div");
	tools.className = "caption-tools";
	const add = (label, action) => {
		const button = document.createElement("button");
		button.type = "button";
		button.className = "link";
		button.textContent = label;
		button.addEventListener("click", () => action(button));
		tools.append(button);
		return button;
	};
	// Only available if the audio arrived while this page was open
	entry.playButton = add("播放译文", () => playTranslation(entry));
	entry.copyButton = add("复制译文", async (button) => {
		await navigator.clipboard.writeText(entry.caption.target.trim());
		button.textContent = "已复制";
		setTimeout(() => { button.textContent = "复制译文"; }, 1500);
	});
	entry.editButton = add("修改", () => editCaption(entry));
	return tools;
}

function playTranslation(entry) {
	if (entry.caption.edited || !entry.chunks.length) {
		// The service only spoke the original translation, if at all
		player.speak(entry.caption.target, entry.caption.language);
	} else {
		entry.replay = player.replay(entry.chunks, entry.caption.final);
	}
}

/// Replaces the texts of the caption with fields until the user is done
function editCaption(entry) {
	const editor = document.createElement("form");
	editor.className = "editor";
	const addField = (label, value) => {
		const field = document.createElement("label");
		field.className = "field";
		const name = document.createElement("span");
		name.textContent = label;
		const input = document.createElement("textarea");
		input.rows = 2;
		input.value = value.trim();
		field.append(name, input);
		editor.append(field);
		return input;
	};
	const source = addField("原文", entry.caption.source);
	const target = addField("译文", entry.caption.target);

	const actions = document.createElement("div");
	actions.className = "editor-actions";
	const close = () => {
		editor.remove();
		entry.element.classList.remove("editing");
		entry.editButton.focus();
	};
	const addAction = (label, isPrimary, action) => {
		const button = document.createElement("button");
		button.type = "button";
		button.className = isPrimary ? "button primary" : "button";
		button.textContent = label;
		button.addEventListener("click", () => {
			action();
			close();
		});
		actions.append(button);
	};
	const { id } = entry.caption;
	if (state.canRetranslate) {
		addAction("按原文重新翻译", true, () => {
			if (source.value.trim()) {
				post("retranslate", { id, source: source.value });
			}
		});
	}
	addAction("保存译文", !state.canRetranslate, () => {
		if (target.value.trim() && target.value.trim() !== entry.caption.target.trim()) {
			post("edit", { id, target: target.value });
		}
	});
	addAction("取消", false, () => {});
	editor.append(actions);
	editor.addEventListener("submit", (event) => event.preventDefault());

	entry.element.classList.add("editing");
	entry.element.lastElementChild.append(editor);
	source.focus();
}

function handleAudio({ caption, pcm }) {
	const entry = captions.get(caption);
	if (entry && entry.caption.own) {
		// Is always generated, but might not be wanted right now
		entry.chunks.push(pcm);
		renderCaption(entry);
		if (entry.replay) {
			player.append(entry.replay, pcm);
			return;
		}
		if (!state.config.wantAudio) {
			return;
		}
	}
	player.add(caption, pcm);
}

/// Colors are assigned in order of appearance, so that they only repeat if there are many speakers
const speakerColors = new Map();
function speakerColor(name) {
	if (!speakerColors.has(name)) {
		speakerColors.set(name, speakerColors.size % 8);
	}
	return speakerColors.get(name);
}

function renderCaption({ element, target, source, caption, chunks, playButton, copyButton, editButton }) {
	// Models that can't stay silent are told to answer with a dash
	const translation = /^[\s\-–—.…]*$/.test(caption.target) ? "" : caption.target.trim();
	const original = caption.source.trim();
	const { config } = state;
	const targetLanguage = caption.own ? caption.language
		: config.direction === "toOther" ? config.otherLanguage : config.myLanguage;
	const same = (caption.own || config.direction !== "both") && !translation && isWrittenIn(original, targetLanguage);
	const untranslated = caption.final && !translation && !same;

	element.classList.toggle("live", !caption.final);
	element.classList.toggle("same", same || untranslated);
	element.hidden = same && !caption.own && $("hideSame").checked;
	if (copyButton) {
		copyButton.hidden = !translation;
		// The audio arrives later than the text
		playButton.hidden = !translation || (!caption.final && !chunks.length);
		editButton.hidden = !caption.final;
	}
	target.replaceChildren(...(same || untranslated ? glossary.mark(original) : glossary.mark(translation)));
	source.replaceChildren(...(untranslated ? ["没有收到译文"] : same ? [] : glossary.mark(original)));
}

/// Shows the name of the speaker only once for consecutive captions
function regroup() {
	let previous = null;
	for (const { element, caption } of captions.values()) {
		if (element.hidden) {
			continue;
		}
		element.classList.toggle("first",
			!previous || previous.session !== caption.session || previous.language !== caption.language || caption.start - previous.start > 60000);
		previous = caption;
	}
}

let isFollowing = true;
$("feed").addEventListener("scroll", () => {
	const feed = $("feed");
	isFollowing = feed.scrollHeight - feed.scrollTop - feed.clientHeight < 80;
	$("latest").hidden = isFollowing;
});
function followLatest() {
	if (isFollowing) {
		$("feed").scrollTop = $("feed").scrollHeight;
	}
}
$("latest").addEventListener("click", () => {
	isFollowing = true;
	followLatest();
});

$("export").addEventListener("click", () => {
	const lines = [...captions.values()].map(({ caption }) =>
		`[${new Date(caption.start).toLocaleString("zh-CN", { hour12: false })}] ${caption.own ? "我" : caption.speaker}\n`
		+ `${caption.target.trim()}\n${caption.source.trim()}\n`);
	const link = document.createElement("a");
	link.href = URL.createObjectURL(new Blob([lines.join("\n")], { type: "text/plain" }));
	link.download = `mumble-${new Date().toISOString().slice(0, 10)}.txt`;
	link.click();
	setTimeout(() => URL.revokeObjectURL(link.href), 10000);
});
$("clear").addEventListener("click", () => {
	if (captions.size && confirm("清空后无法恢复。需要保留的话，请先导出文本。确定清空字幕？")) {
		post("clear");
	}
});

/* Spoken translations */

const player = {
	context: null,
	/// Captions in the order in which they are played: { id, chunks, complete }
	queue: [],
	/// IDs of recent captions that are complete. Their audio might still arrive.
	completed: new Set(),
	time: 0,

	add(id, pcm) {
		let entry = this.queue.find((candidate) => candidate.id === id);
		if (!entry) {
			entry = { id, chunks: [], complete: this.completed.has(id) };
			this.queue.push(entry);
		}
		entry.chunks.push(pcm);
		this.play();
	},
	complete(id) {
		this.completed.add(id);
		if (this.completed.size > 50) {
			this.completed.delete(this.completed.values().next().value);
		}
		const entry = this.queue.find((candidate) => candidate.id === id);
		if (entry) {
			entry.complete = true;
			this.play();
		}
	},
	/// The audio arrives in real time, that is, long after the text. If it isn't complete, the rest has to be appended.
	/// Uses a voice of the browser
	speak(text, language) {
		this.stop();
		const utterance = new SpeechSynthesisUtterance(text);
		utterance.lang = language;
		speechSynthesis.speak(utterance);
	},
	replay(chunks, complete) {
		this.stop();
		const entry = { id: null, chunks: [...chunks], complete };
		this.queue.push(entry);
		this.play();
		return entry;
	},
	append(entry, pcm) {
		if (entry.isStopped) {
			return;
		}
		entry.chunks.push(pcm);
		if (!this.queue.includes(entry)) {
			// Has already been played
			this.queue.push(entry);
		}
		this.play();
	},
	finish(entry) {
		if (entry) {
			entry.complete = true;
			this.play();
		}
	},
	/// Only the first caption is played, so that people who talked at the same time are read out one after another
	play() {
		// The microphone would pick it up, even if another page is being used for speaking
		if (microphone.isActive || (status && status.capturing)) {
			return;
		}
		while (this.queue.length) {
			const [entry] = this.queue;
			entry.chunks.splice(0).forEach((chunk) => this.schedule(chunk));
			if (!entry.complete) {
				return;
			}
			this.queue.shift();
		}
	},
	schedule(base64) {
		const bytes = Uint8Array.from(atob(base64), (character) => character.charCodeAt(0));
		const samples = new Int16Array(bytes.buffer, 0, bytes.length >> 1);
		if (!samples.length) {
			return;
		}
		this.context ||= new AudioContext({ sampleRate: 24000 });
		const buffer = this.context.createBuffer(1, samples.length, 24000);
		buffer.getChannelData(0).set(Float32Array.from(samples, (sample) => sample / 32768));
		const source = this.context.createBufferSource();
		source.buffer = buffer;
		source.connect(this.context.destination);
		this.time = Math.max(this.time, this.context.currentTime + 0.05);
		source.start(this.time);
		this.time += buffer.duration;
	},
	stop() {
		speechSynthesis.cancel();
		this.queue.forEach((entry) => { entry.isStopped = true; });
		if (this.context) {
			this.context.close();
		}
		Object.assign(this, { context: null, queue: [], time: 0 });
	},
};
// Browsers only allow playback after the user interacted with the page
document.addEventListener("click", () => player.context && player.context.resume());

$("run").addEventListener("click", () => {
	const active = status && (status.state === "connecting" || status.state === "running");
	if (active) {
		player.stop();
	}
	post(active ? "stop" : "start");
});

/* Own speech */

const microphone = {
	isActive: false,
	/// Whether Mumble has been listening since the button was pressed
	wasCapturing: false,
	timer: null,
	/// Keeps the requests in order, even if the button is only touched briefly
	pending: Promise.resolve(),

	send(active) {
		this.pending = this.pending.then(() => post("speak", { active }));
	},
	set(active) {
		if (active === this.isActive) {
			return;
		}
		this.isActive = active;
		this.wasCapturing = false;
		clearInterval(this.timer);
		if (active) {
			// It would be picked up by the microphone
			player.stop();
			// Without being told repeatedly, Mumble assumes that the page is gone
			this.timer = setInterval(() => this.send(true), 1000);
		}
		this.send(active);
		this.render();
	},
	render() {
		const isCapturing = this.isActive && status && status.capturing;
		this.wasCapturing ||= isCapturing;
		$("speak").classList.toggle("active", this.isActive);
		$("speak").textContent = !this.isActive ? "按住说话"
			: isCapturing ? "正在听，松开结束"
				: this.wasCapturing || (status && status.message) ? "已停止听，请松开" : "正在准备";
	},
};
$("speak").addEventListener("pointerdown", (event) => {
	if (event.button === 0) {
		$("speak").setPointerCapture(event.pointerId);
		microphone.set(true);
	}
});
$("speak").addEventListener("keydown", (event) => {
	if (event.key === " " || event.key === "Enter") {
		event.preventDefault();
		microphone.set(true);
	}
});
for (const type of ["pointerup", "pointercancel", "lostpointercapture", "keyup", "blur"]) {
	$("speak").addEventListener(type, () => microphone.set(false));
}
$("speak").addEventListener("contextmenu", (event) => event.preventDefault());
window.addEventListener("blur", () => microphone.set(false));

/* Glossary */

const glossary = {
	/// Lower case name -> entry
	names: new Map(),
	systems: new Map(),
	entries: [],
	pattern: null,

	async load(enabled) {
		Object.assign(this, { names: new Map(), systems: new Map(), entries: [], pattern: null });
		if (enabled) {
			const [terms, sde] = await Promise.all(
				["/eve-terms.json", "/eve-sde.json"].map(async (path) => (await fetch(path)).json()));

			const add = (en, zh, note, strict) => {
				const known = this.names.get(en.toLowerCase());
				if (known && known.zh === zh) {
					return;
				}
				const entry = { en, zh, note, strict };
				this.entries.push(entry);
				if (!known) {
					this.names.set(en.toLowerCase(), entry);
				}
			};
			terms.forEach(({ en, zh, note }) => add(en, zh, note || "", false));
			// Many names are also ordinary words, so that they only count if they are capitalized
			sde.groups.forEach(([en, zh]) => add(en, zh, "舰船类型", true));
			sde.ships.forEach(([en, zh, group]) => add(en, zh, group, true));
			sde.regions.forEach(([en, zh]) => add(en, zh, "星域", true));

			const names = [...this.names.keys()].sort((a, b) => b.length - a.length)
				.map((name) => name.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"));
			this.pattern = new RegExp(
				`(?<![\\w-])(?:${names.join("|")}|[a-z0-9]{1,5}-[a-z0-9]{1,5}|j\\d{6})(?![\\w-])`, "gi");

			sde.systems.forEach(([en, zh, region, security]) => {
				const entry = { en, zh, note: `${sde.regions[region][1]}，安全等级 ${security}`, strict: false };
				this.systems.set(en.toLowerCase(), entry);
				this.entries.push(entry);
			});
		}
		captions.forEach(renderCaption);
		this.search();
	},

	/// Splits the text into nodes, in which the terms are explained
	mark(text) {
		if (!this.pattern) {
			return [text];
		}
		const nodes = [];
		let end = 0;
		for (const match of text.matchAll(this.pattern)) {
			const key = match[0].toLowerCase();
			const entry = this.names.get(key) || this.systems.get(key);
			if (!entry || (entry.strict && match[0][0] === match[0][0].toLowerCase())) {
				continue;
			}
			const element = document.createElement("abbr");
			element.textContent = match[0];
			element.title = [entry.zh === entry.en ? "" : entry.zh, entry.note].filter(Boolean).join("：");
			nodes.push(text.slice(end, match.index), element);
			end = match.index + match[0].length;
		}
		nodes.push(text.slice(end));
		return nodes;
	},

	search() {
		const query = $("term-search").value.trim().toLowerCase();
		const rank = ({ en, zh }) => {
			const name = en.toLowerCase();
			return name === query || zh === query ? 0 : name.startsWith(query) || zh.startsWith(query) ? 1
				: name.includes(query) || zh.includes(query) ? 2 : 3;
		};
		const results = query
			? this.entries.map((entry) => [rank(entry), entry]).filter(([value]) => value < 3)
				.sort(([a], [b]) => a - b).map(([, entry]) => entry)
			: this.entries;
		$("term-results").replaceChildren(...results.slice(0, 40).map(({ en, zh, note }) => {
			const item = document.createElement("li");
			const name = document.createElement("b");
			name.textContent = en;
			const hint = document.createElement("small");
			hint.textContent = note;
			item.append(name, zh === en ? "" : zh, hint);
			return item;
		}));
	},
};
$("term-search").addEventListener("input", () => glossary.search());

/* Floating captions, which stay on top of other windows */

const floating = {
	window: null,

	async toggle() {
		if (this.window) {
			this.window.close();
			return;
		}
		this.window = await documentPictureInPicture.requestWindow({ width: 560, height: 200 });
		const { document: page } = this.window;
		const style = page.createElement("link");
		style.rel = "stylesheet";
		style.href = new URL("/style.css", location.href).href;
		page.head.append(style);
		page.body.className = "floating";
		this.window.addEventListener("pagehide", () => {
			this.window = null;
			$("float").textContent = "悬浮字幕";
		});
		$("float").textContent = "关闭悬浮字幕";
		this.render();
	},
	render() {
		if (this.window) {
			const latest = [...captions.values()].filter(({ element }) => !element.hidden).slice(-3);
			this.window.document.body.replaceChildren(
				...latest.map(({ element }) => this.window.document.importNode(element, true)));
		}
	},
};
$("float").hidden = !("documentPictureInPicture" in window);
$("float").addEventListener("click", () => floating.toggle());

/* Side panel */

$("toggle-panel").addEventListener("click", () => {
	$("panel").hidden = !$("panel").hidden;
	$("toggle-panel").setAttribute("aria-expanded", !$("panel").hidden);
	followLatest();
});
for (const name of ["settings", "terms"]) {
	$(`tab-${name}`).addEventListener("click", () => {
		for (const other of ["settings", "terms"]) {
			$(other).hidden = other !== name;
			$(`tab-${other}`).setAttribute("aria-selected", other === name);
		}
	});
}

listen();
