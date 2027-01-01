import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { promptLimits, measurePrompt, planningLabel, containsPrivateCredentials } from '../.test-build/adapters/setupPrompt.js';
import { clone, powerOnly } from '../.test-build/adapters/editing.js';
import * as setup from '../.test-build/stores/setup.js';
import { setupAuth } from '../.test-build/api/setup.js';
import { modelLabels, refreshLabels } from '../.test-build/stores/modelLabels.js';
import { manual } from '../.test-build/stores/manual.js';
const base = JSON.parse(readFileSync(new URL('../../../../config/empty-home.json', import.meta.url)));
const limits = { message_codepoints: 12000, message_bytes: 48000 };
const credentialCases = JSON.parse(readFileSync(new URL('../../../../tests/admin/setup-credential-cases.json', import.meta.url)));
const defer = () => { let resolve; const promise = new Promise(r => { resolve = r; }); return { promise, resolve }; };
function candidate() {
    const c = clone(base), d = { id:'lamp', name:'Лампа', kind:'generic', room_id:null, enabled:true, spoken_aliases:['лампа'], state:[], action_ids:[] };
    c.devices.push(d); powerOnly(c,d); return c;
}
async function fixture(handler, model = () => ({ok:true,enabled:false,local_label:'Firefly',version:0,commands:'local',setup:'local',profiles:[]})) {
    const previous = globalThis.fetch, memory = new Map(), calls=[];
    globalThis.sessionStorage = { getItem:k=>memory.get(k)??null, setItem:(k,v)=>memory.set(k,v), removeItem:k=>memory.delete(k) };
    setupAuth.token=''; setup.session.value=null; setup.proposal.value=null; setup.setupBusy.value=false; setup.messagePending.value=false; setup.cancelBusy.value=false; setup.cancelRequested.value=false; setup.composer.value=''; setup.conversation.value=[]; setup.setupNotice.value=''; setup.sendFailed.value=false; setup.context();
    manual.base.value=null; manual.candidate.value=null; manual.task.value=null; manual.busy.value=false;
    let state={ok:true,active:false,status:'idle',limits};
    const ctx={ calls, memory, get state(){return state;}, set state(v){state=v;}, close(){globalThis.fetch=previous;setupAuth.token='';setup.session.value=null;setup.proposal.value=null;setup.cancelRequested.value=false;} };
    globalThis.fetch=async(path, options={})=>{
        const body=options.body?JSON.parse(options.body):undefined; calls.push({path,body}); let reply;
        if(path==='/api/ai/models')reply=await model(state.active);
        else if(path==='/api/setup/status'||path==='/api/setup/heartbeat')reply=state;
        else if(path==='/api/config')reply={ok:true,hash:'base',revision:1,configuration:base};
        else if(path==='/api/setup/start')reply=state={ok:true,active:true,status:'editing',limits,version:0,session_id:'owner',configuration:base};
        else if(path==='/api/config/validate')reply={ok:true,valid:true};
        else if(path==='/api/setup/draft')reply=state={...state,version:state.version+1,configuration:body.configuration};
        else reply=await handler(path,body,ctx);
        return new Response(JSON.stringify(reply),{status:reply.ok===false?409:200});
    };
    await setup.startSetup(); return ctx;
}
test('prompt limits count Unicode codepoints and UTF-8 bytes without truncation; server capability has legacy fallback',()=>{
    assert.deepEqual(promptLimits(),{message_codepoints:4000,message_bytes:16000});
    assert.deepEqual(promptLimits({message_codepoints:NaN,message_bytes:-1}),promptLimits());
    const text='А😀\n';assert.deepEqual(measurePrompt(text,limits),{codepoints:3,bytes:7,exceeds:false});
    assert.equal(measurePrompt('я'.repeat(12000),limits).exceeds,false);
    assert.equal(measurePrompt('я'.repeat(12001),limits).exceeds,true);
    assert.equal(measurePrompt('😀'.repeat(100),{message_codepoints:100,message_bytes:399}).exceeds,true);
    assert.equal(planningLabel({phase:'reading',step:1,total_steps:3}),'Разбираем описание: шаг 1 из 3…');
    assert.equal(planningLabel({phase:'language_profile'}),'Подбираем речевые фразы…');
});
test('long mixed natural-language prompt reaches AI intact instead of HTTP extractor and last source survives reload',async()=>{
    const text='Создай кухню и подключённую MQTT лампу.\nHTTP адрес для другого прибора: http://192.168.1.8.\n'+ 'Пока нужны только включение и выключение, без яркости.\n'.repeat(90);
    const ctx=await fixture(async(path,body,c)=>{assert.equal(path,'/api/setup/message');assert.equal(body.text,text);return c.state={...c.state,version:1,configuration:candidate()};});
    try {
        setup.composer.value=text;await setup.sendMessage();assert.deepEqual(setup.setupIssues.value,[]);assert.ok(setup.proposal.value);assert.equal(setup.lane.value,'semantic');
        assert.equal(ctx.calls.filter(c=>c.path==='/api/setup/message').length,1);assert.equal(ctx.calls.some(c=>/apply|command|probe|poll/.test(c.path)),false);
        assert.equal(manual.candidate.value.devices.length,0,'not accepted or applied');
        setup.composer.value='';setup.conversation.value=[];await setup.restoreSession();assert.equal(setup.composer.value,text);assert.equal(setup.conversation.value[0].text,text);
        const saved=JSON.parse(ctx.memory.get('firefly-v2-setup-owner'));assert.equal(saved.sourceText,text);assert.equal(saved.conversation,undefined,'no persistent transcript');
    } finally {ctx.close();}
});
test('oversized text stays editable without HTTP message, incomplete checkpoint, or automatic retry',async()=>{
    const ctx=await fixture(()=>{throw Error('Unexpected mutation');});
    try {const text='я'.repeat(12001);setup.composer.value=text;await setup.sendMessage();assert.equal(setup.composer.value,text);assert.match(setup.setupIssues.value[0].message,/слишком длинный/);assert.equal(ctx.state.status,'editing');assert.equal(ctx.calls.filter(c=>c.path==='/api/setup/message').length,0);assert.equal(setup.ready.value,true);}finally{ctx.close();}
});
test('discard incomplete request restores checkpoint and source for editing, without resending or Apply',async()=>{
    const text='Создай лампу';const ctx=await fixture(async(path,body,c)=>{
        if(path==='/api/setup/message'){c.state={...c.state,version:1,status:'planning_failed',message_incomplete:true};return{ok:false,errors:[{code:'setup_failed',path:'',message:'invalid_ai_response'}]};}
        assert.equal(path,'/api/setup/discard_message');assert.equal(body.version,1);return c.state={...c.state,version:2,status:'editing',message_incomplete:false};
    });
    try {setup.composer.value=text;await setup.sendMessage();assert.equal(setup.ready.value,false);setup.composer.value='';await setup.discardMessage();assert.equal(setup.composer.value,text);assert.equal(setup.ready.value,true);assert.equal(ctx.calls.filter(c=>c.path==='/api/setup/message').length,1);assert.equal(ctx.calls.some(c=>/apply|command|probe|poll/.test(c.path)),false);}finally{ctx.close();}
});
test('status and cancellation reach server during a pending AI request; late result cannot become accepted proposal',async()=>{
    const entered=defer(),finish=defer();const ctx=await fixture(async(path,body,c)=>{
        if(path==='/api/setup/message'){c.state={...c.state,status:'planning',message_incomplete:true,progress:{phase:'reading',step:1,total_steps:2}};entered.resolve();await finish.promise;return {...c.state,status:'editing',version:1,configuration:candidate(),message_incomplete:false};}
        assert.equal(path,'/api/setup/cancel');assert.equal(body.session_id,'owner');return {ok:true,active:true,status:'cancel_pending'};
    });
    try {
        setup.composer.value='Создай лампу';const pending=setup.sendMessage();await entered.promise;
        await setup.pollStatus();assert.equal(setup.session.value.progress.phase,'reading');assert.equal(setup.canCancel.value,true);
        await setup.cancelSetup();assert.equal(setup.cancelRequested.value,true);assert.equal(setup.ready.value,false);
        ctx.state={...ctx.state,active:false,status:'cancelled_draft_saved'};finish.resolve();await pending;
        assert.equal(setup.proposal.value,null);assert.equal(manual.candidate.value.devices.length,0);assert.equal(ctx.calls.filter(c=>c.path==='/api/setup/cancel').length,1);
        assert.equal(ctx.calls.some(c=>/apply|command|probe|poll/.test(c.path)),false);
    } finally{finish.resolve();ctx.close();}
});
test('server-grounded connection proposal is validated before Review; unmarked physical changes retain legacy rejection',async()=>{
    for(const scoped of [false,true]) {
        const after=candidate();after.connections=[{id:'broker',name:'Брокер',type:'mqtt',enabled:true,timeout_ms:2000,network:{host:'127.0.0.1',port:1883},mqtt:{tls:false,credentials_id:'iot'}}];
        const ctx=await fixture(async(path,body,c)=>{assert.equal(path,'/api/setup/message');return c.state={...c.state,version:1,configuration:after,...(scoped?{proposal_scope:'configuration'}:{})};});
        try {setup.composer.value='Подключи лампу к MQTT';await setup.sendMessage();assert.equal(!!setup.proposal.value,scoped);assert.equal(ctx.calls.filter(c=>c.path==='/api/config/validate').length,scoped?1:0);assert.equal(ctx.calls.some(c=>/apply|command|probe|poll/.test(c.path)),false);assert.equal(manual.candidate.value.connections?.length??0,0);}finally{ctx.close();}
    }
});
test('private credentials stay only in editable composer and never reach session storage, history, or AI',async()=>{
    for(const text of ['MQTT password=not-a-real-secret','Логин=fictional','Пароль неизвестен', '{"token":"fictional"}',
        'api_key=synthetic-test-value', 'X-API-Key: fictional', 'Bearer synthetic-test-value', 'Мой токен fictional',
        'Ключ доступа: fictional', 'API ключ fictional', 'sk-synthetic-test-value']) {
        const ctx=await fixture(()=>{throw Error('Unexpected mutation');});
        try {
            setup.composer.value=text;
            assert.equal(setup.saveInputForReload(), false, text);
            assert.equal(ctx.memory.has('firefly-v2-setup-input'), false);
            await setup.sendMessage();
            assert.equal(setup.composer.value,text);
            assert.match(setup.setupIssues.value[0].message,/credentials_id/);
            assert.equal(setup.setupIssues.value[0].path,'/text');
            assert.equal(setup.sendFailed.value,true);
            assert.match(setup.setupNotice.value,/Запрос не отправлен/);
            assert.equal(setup.conversation.value.length,0);
            assert.equal(ctx.calls.some(c=>c.path==='/api/setup/message'),false);
            assert.equal([...ctx.memory.values()].some(v=>v.includes(text)),false);
        } finally {ctx.close();}
    }
});
test('client and server share value-free credential instruction cases; assignments still stay private',()=>{
    for(const c of credentialCases)assert.equal(containsPrivateCredentials(c.text),c.blocked,c.text);
});
test('long owner prompt with value-free credential instructions is sent once and has immediate feedback while pending',async()=>{
    const entered=defer(),finish=defer();
    const text='Подготовь три тестовые зоны и четыре устройства.\n'+'Существующие настройки сохрани, команды не отправляй.\n'.repeat(60)+'Если требуется авторизация, не придумывай логин и пароль. Оставь этот вопрос для меня.';
    const ctx=await fixture(async(path,body,c)=>{assert.equal(path,'/api/setup/message');assert.equal(body.text,text);entered.resolve();await finish.promise;return c.state={...c.state,version:1,configuration:candidate()};});
    try {
        setup.composer.value=text;const pending=setup.sendMessage();await entered.promise;
        assert.equal(setup.setupBusy.value,true);assert.equal(setup.messagePending.value,true);assert.equal(setup.sendFailed.value,false);assert.match(setup.setupNotice.value,/обрабатывается ИИ/);
        await setup.sendMessage();assert.equal(ctx.calls.filter(c=>c.path==='/api/setup/message').length,1,'duplicate submit is ignored while pending');
        finish.resolve();await pending;assert.equal(setup.setupBusy.value,false);assert.equal(setup.messagePending.value,false);assert.equal(setup.sendFailed.value,false);assert.ok(setup.proposal.value);assert.match(setup.setupNotice.value,/ИИ подготовил предложение/);
        assert.equal(ctx.calls.some(c=>/apply|command|probe|poll/.test(c.path)),false);
    }finally{finish.resolve();ctx.close();}
});
test('server failure after submission does not claim the request was never sent or retry it',async()=>{
    const ctx=await fixture(()=>({ok:false,errors:[{code:'setup_failed',path:'/text',message:'test model failure'}]}));
    try {setup.composer.value='Создай лампу';await setup.sendMessage();assert.equal(setup.sendFailed.value,true);assert.match(setup.setupNotice.value,/Готовое предложение не получено/);assert.doesNotMatch(setup.setupNotice.value,/Запрос не отправлен/);assert.equal(ctx.calls.filter(c=>c.path==='/api/setup/message').length,1);}finally{ctx.close();}
});
test('completed proposal after reload during planning is recovered for review without acceptance or another AI request',async()=>{
    const ctx=await fixture(()=>{throw Error('Unexpected mutation');});
    try {
        const saved=JSON.parse(ctx.memory.get('firefly-v2-setup-owner'));saved.sourceText='Создай лампу';saved.retryText=saved.sourceText;ctx.memory.set('firefly-v2-setup-owner',JSON.stringify(saved));
        ctx.state={...ctx.state,status:'planning',message_incomplete:true,progress:{phase:'planning',step:1,total_steps:1}};
        await setup.restoreSession();assert.equal(setup.proposal.value,null);assert.equal(setup.composer.value,'Создай лампу');
        ctx.state={...ctx.state,status:'editing',message_incomplete:false,version:1,configuration:candidate(),proposal_scope:'configuration'};
        await setup.refreshSession();assert.ok(setup.proposal.value);assert.equal(setup.proposal.value.version,1);assert.equal(manual.candidate.value.devices.length,0);assert.equal(ctx.calls.some(c=>/setup\/message|apply|command|probe|poll/.test(c.path)),false);
    }finally{ctx.close();}
});
test('resuming interrupted server draft preserves the exact retry text and never submits automatically',async()=>{
    const text='Создай кухню и подключи свет через MQTT. Ничего не применяй.';let messages=0;
    const ctx=await fixture(async(path,body,c)=>{
        if(path==='/api/setup/resume')return c.state={...c.state,active:true,status:'planning_failed',session_id:'resumed-owner'};
        assert.equal(path,'/api/setup/message');assert.equal(body.text,text);
        if(++messages===1){c.state={...c.state,version:1,status:'planning_failed',message_incomplete:true};return{ok:false,errors:[{code:'setup_failed',path:'',message:'timeout'}]};}
        return c.state={...c.state,version:2,status:'editing',message_incomplete:false,configuration:candidate()};
    });
    try {
        setup.composer.value=text;await setup.sendMessage();
        ctx.state={...ctx.state,active:false};await setup.pollStatus();
        assert.equal(setupAuth.token,'');assert.equal(JSON.parse(ctx.memory.get('firefly-v2-setup-owner')).token,undefined);
        setup.composer.value='';
        await setup.restoreSession();assert.equal(setup.composer.value,text);assert.equal(messages,1);
        await setup.startSetup(true);assert.equal(messages,1);assert.equal(setup.composer.value,text);
        await setup.sendMessage(true);assert.equal(messages,2);assert.ok(setup.proposal.value);
        assert.equal(ctx.calls.some(c=>/apply|command|probe|poll/.test(c.path)),false);
    }finally{ctx.close();}
});
test('fresh-tab explicit retry from composer remains visible after a later reload',async()=>{
    const text='Добавь торшер в гостиную';const ctx=await fixture(async(path,body,c)=>{
        assert.equal(path,'/api/setup/message');assert.equal(body.text,text);
        c.state={...c.state,status:'planning_failed',message_incomplete:true};
        return {ok:false,errors:[{code:'setup_failed',path:'',message:'model failure'}]};
    });
    try {
        ctx.state={...ctx.state,status:'planning_failed',message_incomplete:true};await setup.pollStatus();
        setup.composer.value=text;await setup.sendMessage(true);setup.composer.value='';
        await setup.restoreSession();assert.equal(setup.composer.value,text);
        assert.equal(ctx.calls.filter(c=>c.path==='/api/setup/message').length,1);
    }finally{ctx.close();}
});

test('editing a proposal keeps the original until the edited copy is staged', async () => {
    const ctx = await fixture(async (path, body, c) => {
        assert.equal(path, '/api/setup/message');
        return c.state = { ...c.state, version: 1, configuration: candidate() };
    });
    try {
        setup.composer.value = 'Добавь лампу';
        await setup.sendMessage();
        const original = setup.proposal.value;
        await setup.editProposal('device', 'lamp');
        manual.task.value.buffer.devices[0].name = 'Не принимать';
        manual.cancel();
        assert.equal(setup.proposal.value, original);
        assert.equal(setup.proposal.value.after.devices[0].name, 'Лампа');
        assert.equal(setup.ready.value, false);
        assert.equal(manual.candidate.value.devices.length, 0);
        assert.equal(ctx.calls.some(c => c.path === '/api/setup/draft'), false);
        await setup.editProposal('device', 'lamp');
        manual.task.value.buffer.devices[0].name = 'Ночник';
        assert.equal(await manual.stage(), true);
        assert.equal(ctx.calls.filter(c => c.path === '/api/setup/draft').length, 1);
        assert.equal(ctx.state.configuration.devices[0].name, 'Ночник');
        assert.deepEqual(manual.candidate.value, ctx.state.configuration);
        assert.equal(setup.proposal.value, null);
        assert.equal(setup.ready.value, true);
        assert.equal(ctx.calls.some(c => /apply|command|poll|execute/.test(c.path)), false);
    } finally { ctx.close(); }
});

test('proposal edit cannot replace another tab’s newer draft or continue after its session ends', async () => {
    const ctx = await fixture(async (path, body, c) => c.state = { ...c.state, version: 1, configuration: candidate() });
    try {
        setup.composer.value = 'Добавь лампу';
        await setup.sendMessage();
        await setup.editProposal('device', 'lamp');
        ctx.state = { ...ctx.state, version: 2 };
        assert.equal(await manual.stage(), false);
        assert.match(manual.issues.value[0].message, /другой вкладкой/);
        ctx.state = { ...ctx.state, active: false, status: 'cancelled' };
        assert.equal(await manual.stage(), false);
        assert.equal(ctx.calls.some(c => c.path === '/api/setup/draft'), false);
        assert.equal(manual.candidate.value.devices.length, 0);
        manual.cancel();
    } finally { ctx.close(); }
});

test('Setup replaces pre-admission labels with the selection locked by the server, or blocks AI if unavailable', async () => {
    const cloud = { ok:true, enabled:true, local_label:'Firefly', version:2, commands:'local', setup:'cloud1',
        profiles:[{ id:'cloud1', provider:'openai', model:'fixture' }] };
    const locked = [];
    let available = true;
    modelLabels.value = {commands:'Firefly', setup:'Firefly', localCommands:true, localSetup:true};
    const ctx = await fixture(() => { throw Error('Unexpected mutation'); }, active => {
        locked.push(active);
        return available ? cloud : {ok:false};
    });
    try {
        assert.deepEqual(locked, [true], 'read after admission');
        assert.equal(modelLabels.value.localSetup, false);
        assert.equal(modelLabels.value.setup, 'OpenAI · fixture');
        available = false;
        await setup.restoreSession();
        assert.equal(modelLabels.value.setup, '');
        setup.composer.value = 'Новая комната';
        await setup.sendMessage();
        assert.match(setup.setupIssues.value[0].message, /подтвердить модель/);
        assert.equal(ctx.calls.some(c => c.path === '/api/setup/message'), false);
        assert.equal(setup.composer.value, 'Новая комната');
        available = true;
        await refreshLabels(true);
        assert.equal(modelLabels.value.localSetup, false);
    } finally { ctx.close(); }
});

test('observer leaves a completed session with no stale proposal and an intact local plan', async () => {
    const ctx = await fixture(() => { throw Error('Unexpected mutation'); });
    try {
        ctx.state = {...ctx.state, version: 3, configuration: candidate()};
        setupAuth.token = '';
        ctx.memory.clear();
        const local = clone(base); local.system.name = 'Свой план';
        manual.candidate.value = local;
        await setup.restoreSession();
        assert.equal(setup.owned.value, false);
        assert.ok(setup.proposal.value);
        assert.match(setup.setupNotice.value, /только просмотр/);
        ctx.state = {...ctx.state, active:false, status:'cancelled_draft_saved'};
        await setup.refreshSession();
        assert.equal(setup.proposal.value, null);
        assert.equal(setup.setupNotice.value, '');
        assert.equal(manual.candidate.value.system.name, 'Свой план');
        assert.equal(manual.dirty.value, true);
    } finally { ctx.close(); }
});

test('a late config response cannot restore an ended observer session', async () => {
    const ctx = await fixture(() => { throw Error('Unexpected mutation'); });
    const started = defer(), release = defer(), fetch = globalThis.fetch;
    try {
        setupAuth.token = '';
        ctx.memory.clear();
        ctx.state = {...ctx.state, version: 3, configuration: candidate()};
        globalThis.fetch = async (path, options) => {
            if (path === '/api/config') { started.resolve(); await release.promise; }
            return fetch(path, options);
        };
        const restoring = setup.restoreSession();
        await started.promise;
        ctx.state = {...ctx.state, active:false, status:'cancelled_draft_saved'};
        await setup.refreshSession();
        release.resolve();
        await restoring;
        assert.equal(setup.session.value.active, false);
        assert.equal(setup.proposal.value, null);
        assert.equal(setup.setupNotice.value, '');
    } finally { release.resolve(); ctx.close(); }
});

test('a later status wins over the initial observer read even when the version is unchanged', async () => {
    const ctx = await fixture(() => { throw Error('Unexpected mutation'); });
    const captured = defer(), release = defer(), fetch = globalThis.fetch;
    try {
        setupAuth.token = '';
        ctx.memory.clear();
        setup.session.value = null;
        const local = clone(base); local.system.name = 'Свой план';
        manual.candidate.value = local;
        ctx.state = {...ctx.state, version: 3, configuration: candidate()};
        globalThis.fetch = async (path, options) => {
            const response = await fetch(path, options);
            if (path === '/api/setup/status') {
                globalThis.fetch = fetch;
                captured.resolve();
                await release.promise;
            }
            return response;
        };
        const restoring = setup.restoreSession();
        await captured.promise;
        ctx.state = {...ctx.state, active:false, status:'cancelled_draft_saved'};
        await setup.refreshSession();
        release.resolve();
        await restoring;
        assert.equal(setup.session.value.active, false);
        assert.equal(manual.setup.value.active, false);
        assert.equal(setup.proposal.value, null);
        assert.equal(setup.setupNotice.value, '');
        assert.equal(manual.candidate.value.system.name, 'Свой план');
        assert.equal(manual.dirty.value, true);
    } finally { release.resolve(); ctx.close(); }
});

test('discard after resume retains edits typed before correction, including across reload', async () => {
    const ctx = await fixture((path, body, c) => {
        if (path === '/api/setup/message') {
            c.state = {...c.state, status:'planning_failed', message_incomplete:true, version:1};
            return {ok:false, errors:[{code:'setup_failed',path:'',message:'invalid_ai_response'}]};
        }
        if (path === '/api/setup/resume') return c.state = {...c.state, active:true, session_id:'resumed'};
        assert.equal(path, '/api/setup/discard_message');
        return c.state = {...c.state, status:'editing', message_incomplete:false, version:2};
    });
    try {
        setup.composer.value = 'Старая просьба';
        await setup.sendMessage();
        ctx.state = {...ctx.state, active:false};
        await setup.pollStatus();
        setup.composer.value = '';
        await setup.restoreSession();
        await setup.startSetup(true);
        assert.equal(setup.composer.value, 'Старая просьба');
        setup.composer.value = 'Моя правка';
        assert.equal(setup.saveInputForReload(), true);
        setup.composer.value = '';
        await setup.restoreSession();
        assert.equal(setup.composer.value, 'Моя правка');
        await setup.discardMessage();
        assert.equal(setup.composer.value, 'Моя правка');
        assert.equal(setup.ready.value, true);
        assert.deepEqual(manual.candidate.value, base);
        assert.equal(ctx.calls.filter(c=>c.path==='/api/setup/message').length,1);
        assert.equal(ctx.calls.some(c=>c.path.endsWith('apply')), false);
    } finally { ctx.close(); }
});

test('an interrupted server draft without a local checkpoint needs explicit review after discard', async () => {
    const ctx = await fixture((path, body, c) => {
        if (path === '/api/setup/resume') return c.state = {...c.state, active:true, status:'planning_failed', session_id:'new-owner'};
        assert.equal(path, '/api/setup/discard_message');
        return c.state = {...c.state, version:4, message_incomplete:false, status:'editing'};
    });
    try {
        ctx.state = {...ctx.state, active:false, version:3, configuration:candidate(), message_incomplete:true};
        await setup.pollStatus();
        ctx.memory.clear();
        await setup.restoreSession();
        await setup.startSetup(true);
        assert.equal(setup.proposal.value, null);
        assert.equal(setup.ready.value, false);
        await setup.discardMessage();
        assert.equal(setup.proposal.value.after.devices[0].id, 'lamp');
        assert.equal(manual.candidate.value.devices.length, 0);
        assert.equal(setup.ready.value, false);
        await setup.rejectProposal();
        assert.equal(ctx.state.configuration.devices.length, 0);
        assert.equal(ctx.calls.some(c => c.path === '/api/setup/message' || c.path.endsWith('apply')), false);
    } finally { ctx.close(); }
});

test('new unsent editor text survives reload after rejection and before Setup, without saving secrets or retrying', async () => {
    const ctx = await fixture(async (path, body, c) => c.state = {...c.state, version:1, configuration:candidate()});
    try {
        setup.composer.value = 'Прежняя просьба';
        await setup.sendMessage();
        await setup.rejectProposal();
        assert.equal(JSON.parse(ctx.memory.get('firefly-v2-setup-owner')).sourceText, '');
        for (const active of [true, false]) {
            if (!active) {
                ctx.state = {...ctx.state, active:false, status:'cancelled_draft_saved'};
                await setup.pollStatus();
            }
            const text = active ? 'Новая просьба' : 'Заранее введённая просьба';
            setup.composer.value = text;
            assert.equal(setup.saveInputForReload(), true);
            setup.composer.value = '';
            await setup.restoreSession();
            assert.equal(setup.composer.value, text);
            assert.equal(ctx.memory.has('firefly-v2-setup-input'), false);
        }
        setup.composer.value = 'password=secret-example';
        assert.equal(setup.saveInputForReload(), false);
        assert.equal([...ctx.memory.values()].some(value => value.includes('secret-example')), false);
        assert.equal(ctx.calls.filter(c=>c.path==='/api/setup/message').length,1);
    } finally { ctx.close(); }
});

test('ordinary input survives a failed initial status and another reload without sending', async () => {
    const ctx = await fixture(() => { throw Error('Unexpected mutation'); });
    const fetch = globalThis.fetch;
    try {
        ctx.state = {...ctx.state, active:false};
        await setup.pollStatus();
        setup.session.value = null;
        setup.composer.value = 'Добавь вентилятор в мастерскую';
        assert.equal(setup.saveInputForReload(), true);
        setup.composer.value = '';
        globalThis.fetch = async () => { throw Error('offline'); };
        await setup.restoreSession();
        assert.equal(setup.setupIssues.value[0].code, 'network_unknown');
        assert.equal(setup.composer.value, 'Добавь вентилятор в мастерскую');
        assert.equal(setup.saveInputForReload(), true);
        setup.composer.value = '';
        globalThis.fetch = fetch;
        await setup.restoreSession();
        assert.equal(setup.composer.value, 'Добавь вентилятор в мастерскую');
        assert.equal(ctx.calls.some(c=>c.path==='/api/setup/message'), false);
    } finally { ctx.close(); }
});

test('HTTP waits for the owner and matching device even across a failed first status', async () => {
    const ctx = await fixture(() => { throw Error('Unexpected mutation'); });
    const fetch = globalThis.fetch;
    try {
        setup.composer.value = 'Добавь свет в холле';
        setup.connectDevice('lamp');
        setup.composer.value = 'Включение POST /lamp {"on":true}';
        setup.saveInputForReload();
        setupAuth.token = '';
        setup.session.value = null;
        setup.composer.value = '';
        setup.lane.value = 'semantic';
        setup.composer.value = '';
        globalThis.fetch = async () => { throw Error('offline'); };
        await setup.restoreSession();
        assert.equal(setup.composer.value, 'Добавь свет в холле');
        assert.equal(setup.owned.value, false);
        setup.saveInputForReload();
        assert.equal(JSON.parse(ctx.memory.get('firefly-v2-setup-input')).device, 'lamp');
        setup.composer.value = '';
        globalThis.fetch = fetch;
        await setup.restoreSession();
        assert.equal(setup.owned.value, true);
        assert.equal(setup.composer.value, 'Включение POST /lamp {"on":true}');
        setup.lane.value = 'semantic';
        assert.equal(setup.composer.value, 'Добавь свет в холле');
        setup.connectDevice('pump');
        assert.equal(setup.composer.value, '');
        assert.equal(ctx.calls.some(c=>c.path==='/api/setup/message'), false);
    } finally { setup.lane.value='semantic'; ctx.close(); }
});

test('legacy plain input migrates only safe requests, never unscoped HTTP or credentials', async () => {
    const ctx = await fixture(() => { throw Error('Unexpected mutation'); });
    try {
        ctx.state = {...ctx.state, active:false};
        await setup.pollStatus();
        for (const [legacy, expected] of [
            ['Добавь лампу в спальню', 'Добавь лампу в спальню'],
            ['POST /fan {"on":true}', ''], ['http://127.0.0.1:51885', ''],
            ['{"text":"GET /old"}', ''],
            ['api_key=synthetic-test-value', ''], ['{"text":"незавершённый', ''],
        ]) {
            setup.composer.value = '';
            ctx.memory.set('firefly-v2-setup-input', legacy);
            await setup.restoreSession();
            assert.equal(setup.composer.value, expected);
            assert.equal(ctx.memory.has('firefly-v2-setup-input'), false);
        }
        ctx.memory.set('firefly-v2-setup-owner', JSON.stringify({lane:'connectivity', device:'fan'}));
        ctx.memory.set('firefly-v2-setup-input','поле on');
        await setup.restoreSession();
        assert.equal(setup.composer.value, '');
        assert.equal(ctx.calls.some(c=>c.path==='/api/setup/message'), false);
    } finally { ctx.close(); }
});
