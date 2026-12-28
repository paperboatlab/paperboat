// What somebody reads in a browser that isn't signed in to a shared hub: that they signed out, and how they come in again,
// or only how to come in. Anybody may get either, so they say nothing of the hub or of who is in it.
import type {ServerResponse} from 'node:http';
import {sendSignInStatusPage} from '@paperboatlab/ui/sign-in-server';

const ways = {
  host: 'For a new link to come in with, run paperboat share on the server.',
  link: 'To come in again, open your invitation link.',
  ask: 'To come in again, ask whoever invited you for a new link.',
};
/** The host has the command; who came with a link for several people has it still; anybody else needs a new one. */
export type Way = keyof typeof ways;

export const sendSignedOutPage = (res: ServerResponse, way: string | null) =>
  sendSignInStatusPage(res, {status: 200, message: 'You signed out. ' + ways[way === 'host' || way === 'link' ? way : 'ask']});

/** At a hub's address without a sign-in. */
export const sendNotInPage = (res: ServerResponse) =>
  sendSignInStatusPage(res, {status: 403, message: 'To come in, open your invitation link.'});
