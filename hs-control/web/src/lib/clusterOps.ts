import { ApiError } from './api';
import type { ClusterHost, ClusterZone, HostRollResult, ZoneMoveResult, WorldHandoverResult } from './api-types';

export type ProcessAction = 'start' | 'stop' | 'restart';
export type ProcessTarget = { node: string; name: string; kind: string; pid: number; state: string; service?: string };

export function controlProcess(p: ProcessTarget) {
	return p.service === 'hs-control' || p.kind === 'hs-control' || /^hs-control(?:[-_.]|$)/.test(p.name);
}

export function criticalProcess(p: ProcessTarget) {
	return controlProcess(p) || /^(world|loginserver|hs-control)(?:[-_.]|$)/.test(p.name) ||
		['world', 'loginserver', 'hs-control'].includes(p.service ?? p.kind);
}

export function processActions(p: ProcessTarget): ProcessAction[] {
	if (p.state === 'stopping') return [];
	return p.pid ? ['stop', 'restart'] : ['start', 'stop', 'restart'];
}

export function processConfirm(p: ProcessTarget, action: ProcessAction) {
	const control = controlProcess(p);
	const impact = action === 'start' ? 'Starts the configured process. Players may regain access to its services.'
		: control ? 'Dashboard access may be interrupted. Players can continue playing while their game services remain available. Stopping this controller may require the hs-node CLI to start it again.'
		: 'Players may be disconnected or lose access to services until the process is running again.';
	return `${action} ${p.name} on ${p.node}? ${impact}`;
}

export function processOutcome(name: string, result: { self?: boolean; state?: string; pid?: number }) {
	return result.self ? 'Controller restart scheduled. Check status after reconnecting.'
		: `${name}: ${result.state ?? 'accepted'}${result.pid ? ' (PID ' + result.pid + ')' : ''}`;
}

export function rollOutcome(result: HostRollResult) {
	return result.state === 'none' ? 'No roll since HS Control started.'
		: `${result.state} · ${result.release ?? ''} · ${result.elapsed_s ?? 0} s · ${result.message ?? ''}`;
}

export function hostShutdownConfirm(host: string) {
	return `Shut down ${host}? All remaining zones save their players and stop, disconnecting players from those zones. Drain first to allow zones to empty; shutdown stops the host now.`;
}

export function pinConfirm(zone: string, pinned: boolean) {
	return `${pinned ? 'Unpin' : 'Pin'} ${zone}? ${pinned ? 'Allows normal placement again (static and isolation restrictions still apply).' : 'Keeps its placement on its primary host.'} Players remain in the current zone.`;
}

export function eligibleHosts(hosts: ClusterHost[], source: ClusterHost, zone: ClusterZone) {
	const runs = (h: ClusterHost) => h.zones.some(z => z.zone_id === zone.zone_id && z.instance_id === zone.instance_id);
	if (!zone.zone || !source.connected || (zone.state && zone.state !== 'running') ||
		hosts.filter(h => h.connected && runs(h)).length !== 1) return [];
	return hosts.filter(h => h.host !== source.host && h.connected && h.accepting && !runs(h) &&
		h.resume_port > 0 && h.resume_port <= 65535 && h.free_slots > 0 && !h.isolation);
}

export function moveConfirm(zone: string, from: string, to: string) {
	return `Move ${zone} from ${from} to ${to}? Players may briefly freeze or see a loading screen. If the move aborts, the source resumes.`;
}

export const rollConfirm = 'Start rolling host replacement? Zones move to replacement hosts. Players may briefly freeze or see a loading screen. If a zone cannot move, the roll stops and the old host is undrained.';
export const abortRollConfirm = 'Abort rolling host replacement? In-flight moves may finish. No new move or pair starts; old hosts with zones are undrained. Players already moved remain on their new host.';
export const handoverConfirm = 'Hand over World? A ready standby world is required. Player zoning and world services may pause briefly; the server may refuse the handover.';

export function moveOutcome(r: ZoneMoveResult) {
	return r.ok ? 'Move committed on target.' : r.on === 'source'
		? `Move refused or aborted on source. ${r.reason ?? ''}`.trim()
		: 'Move outcome unknown. Check cluster status before retrying.';
}

export function handoverOutcome(r: WorldHandoverResult) {
	if (r.result === 'failed' && /timeout|timed out|within \d+ s|unanswered|did not answer/i.test(r.message))
		return `Handover outcome unknown. Check world status before retrying. ${r.message}`;
	return `World handover ${r.result} (${r.stage}): ${r.message}`;
}

export function operationError(e: unknown) {
	if (e instanceof ApiError) {
		const body = e.body as Partial<ZoneMoveResult & WorldHandoverResult> | null;
		if (typeof body?.ok === 'boolean' && body.on) return moveOutcome(body as ZoneMoveResult);
		if (body?.result && body.stage) return handoverOutcome(body as WorldHandoverResult);
		if (e.status === 0 || e.status === 504 || e.code === 'unknown' || /timeout|timed out|unanswered|did not answer/i.test(e.code + ' ' + e.message))
			return `Outcome unknown. Check status before retrying. ${e.message}`;
		return e.message;
	}
	return `Outcome unknown. Check status before retrying. ${String(e)}`;
}

// Keep a request locked even if the operator navigates away and back.
const pending = new Set<string>();
export async function exclusiveOperation<T>(key: string, run: () => Promise<T>): Promise<T> {
	if (pending.has(key)) throw new Error('Operation already in progress');
	pending.add(key);
	try { return await run(); }
	finally { pending.delete(key); }
}

// Poll only while visible, with at most one outstanding read.
export function visiblePoll(load: () => Promise<void>, interval = 2000) {
	let active = true;
	let running = false;
	let timer: ReturnType<typeof setTimeout> | undefined;
	async function poll() {
		clearTimeout(timer);
		if (!active || running || document.visibilityState !== 'visible') return;
		running = true;
		try { await load(); }
		finally {
			running = false;
			if (active && document.visibilityState === 'visible') timer = setTimeout(poll, interval);
		}
	}
	function visibility() {
		clearTimeout(timer);
		if (document.visibilityState === 'visible') void poll();
	}
	document.addEventListener('visibilitychange', visibility);
	void poll();
	return () => {
		active = false;
		clearTimeout(timer);
		document.removeEventListener('visibilitychange', visibility);
	};
}
