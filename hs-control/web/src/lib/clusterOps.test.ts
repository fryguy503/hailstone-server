import { describe, expect, it } from 'vitest';
import { ApiError } from './api';
import type { ClusterHost, ClusterZone, WorldHandoverResult } from './api-types';
import { abortRollConfirm, controlProcess, criticalProcess, eligibleHosts, exclusiveOperation, handoverConfirm, handoverOutcome,
	hostShutdownConfirm, moveConfirm, moveOutcome, operationError, pinConfirm, processActions, processConfirm, processOutcome, rollConfirm, rollOutcome } from './clusterOps';

const zone = { zone: 'qeynos', zone_id: 1, instance_id: 0, state: 'running' } as ClusterZone;
const source = { host: 'one', connected: true, zones: [zone] } as ClusterHost;
const target = { host: 'two', connected: true, accepting: true, resume_port: 9000, free_slots: 1, zones: [] } as unknown as ClusterHost;
const process = { node: 'node', name: 'world-b', kind: '', state: 'running', pid: 42 };

describe('cluster operation eligibility', () => {
	it('requires a single running source and a connected accepting target with capacity and a resume port', () => {
		const hosts = [source, target, { ...target, host: 'draining', accepting: false },
			{ ...target, host: 'down', connected: false }, { ...target, host: 'full', free_slots: 0 },
			{ ...target, host: 'no-port', resume_port: 0 }, { ...target, host: 'isolated', isolation: true }];
		expect(eligibleHosts(hosts, source, zone)).toEqual([target]);
		expect(eligibleHosts([...hosts, { ...target, host: 'duplicate', zones: [zone] }], source, zone)).toEqual([]);
		expect(eligibleHosts(hosts, source, { ...zone, state: 'stopping' })).toEqual([]);
		expect(eligibleHosts(hosts, { ...source, connected: false }, zone)).toEqual([]);
	});
	it('offers configured process actions and identifies critical names and binary roles', () => {
		expect(processActions(process)).toEqual(['stop', 'restart']);
		expect(processActions({ ...process, state: 'stopped', pid: 0 })).toContain('start');
		expect(processActions({ ...process, state: 'stopping' })).toEqual([]);
		expect(criticalProcess(process)).toBe(true);
		expect(criticalProcess({ ...process, name: 'custom', service: 'loginserver' })).toBe(true);
		expect(controlProcess({ ...process, service: 'hs-control' })).toBe(true);
		expect(controlProcess(process)).toBe(false);
	});
	it('prevents duplicate submissions while an operation is outstanding', async () => {
		let finish!: () => void;
		const first = exclusiveOperation('test', () => new Promise<void>(resolve => finish = resolve));
		await expect(exclusiveOperation('test', async () => {})).rejects.toThrow('already in progress');
		finish();
		await first;
		await expect(exclusiveOperation('test', async () => 42)).resolves.toBe(42);
	});
});

describe('cluster confirmations', () => {
	it('describes players and the selected targets', () => {
		expect(processConfirm(process, 'stop')).toMatch(/world-b.*Players may be disconnected/);
		expect(processConfirm({ ...process, service: 'hs-control' }, 'restart')).toContain('Dashboard access');
		expect(hostShutdownConfirm('one')).toMatch(/one.*disconnecting players.*Drain first/);
		expect(pinConfirm('qeynos', false)).toMatch(/Pin qeynos.*Players remain/);
		expect(pinConfirm('qeynos', true)).toMatch(/Unpin qeynos.*Players remain/);
		expect(moveConfirm('qeynos', 'one', 'two')).toMatch(/one to two.*Players may briefly freeze/);
		expect(rollConfirm).toContain('Players may briefly freeze');
		expect(abortRollConfirm).toContain('Players already moved');
		expect(handoverConfirm).toContain('Player zoning');
	});
});

describe('cluster responses', () => {
	it('maps process acceptance and all roll states', () => {
		expect(processOutcome('world', { state: 'running', pid: 42 })).toContain('PID 42');
		expect(processOutcome('world', { state: 'stopped' })).toContain('stopped');
		expect(processOutcome('hs-control', { self: true })).toContain('restart scheduled');
		expect(rollOutcome({ state: 'none' })).toContain('No roll');
		for (const state of ['running', 'aborting', 'aborted', 'done', 'failed']) {
			expect(rollOutcome({ state, message: 'detail' })).toContain(state);
		}
	});
	it('maps committed, refused, and aborted zone moves including non-2xx bodies', () => {
		expect(moveOutcome({ ok: true, on: 'target' })).toContain('committed');
		for (const status of [409, 502]) {
			expect(operationError(new ApiError(status, 'http_' + status, '', null,
				{ ok: false, on: 'source', reason: 'digest mismatch' }))).toContain('digest mismatch');
		}
	});
	it('maps all world handover results, with timed-out steps unknown', () => {
		const result = { result: 'done', stage: 'done', message: 'new leader' } as WorldHandoverResult;
		expect(handoverOutcome(result)).toContain('done');
		for (const [status, outcome] of [[409, 'refused'], [502, 'failed']] as const) {
			expect(operationError(new ApiError(status, 'http_' + status, '', null,
				{ ...result, result: outcome, message: 'server detail' }))).toContain(outcome);
		}
		expect(handoverOutcome({ ...result, result: 'failed', message: 'no other world led within 30 s' })).toContain('unknown');
	});
	it.each([400, 403, 404, 409, 429, 501, 502, 503])('retains refusal details for HTTP %i', (status) => {
		expect(operationError(new ApiError(status, 'refused', 'server refusal'))).toBe('server refusal');
	});
	it('preserves unsupported operation refusals', () => {
		expect(operationError(new ApiError(501, 'unknown_op', 'unsupported'))).toBe('unsupported');
	});
	it.each([0, 504])('reports HTTP %i as unknown', (status) => {
		expect(operationError(new ApiError(status, 'unanswered', 'no reply'))).toMatch(/Outcome unknown.*Check status/);
	});
});
