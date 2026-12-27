// What somebody reads who signed out of a shared hub in a browser: that they did, and how they come in again. Anybody may
// open it, so it says nothing of the hub or of who is in it.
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
