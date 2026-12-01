// NukemNet's lobby chat, passed to and from the game over a named pipe
// (Windows; elsewhere the functions do nothing). Shared by Duke Nukem 3D / Ion
// Fury and Blood: each game's chatpipe.cpp gives the pipe's name, which the
// NukemNet launcher knows the game by (do not change one without the
// launcher), and how a line is shown in the game.
//
// Header-only and included by one file of each game: the state is that file's.
#pragma once
#ifndef nnbchatpipe_h_
#define nnbchatpipe_h_

#include "compat.h"
#include "osd.h"
#include "log.h"
#include "sjson.h"

enum { NNB_CHATPIPE_MESSAGE, NNB_CHATPIPE_JOIN, NNB_CHATPIPE_LEAVE };
typedef void (*nnb_chatpipe_show_t)(int kind, const char *user, const char *text);

#define CHATPIPE_BUFSIZE 4096
#define CHATPIPE_TIMEOUT 5000

static char cpTempBuf[CHATPIPE_BUFSIZE];
static bool pipeActive = false;
static char cpPipeName[64];
static nnb_chatpipe_show_t cpShow;

// Platform-agnostic functions.
static void ChatPipe_WriteToPipe(const char* message);

static bool ChatPipe_ParseJSON(const char* data)
{
	sjson_context* jsonCtx = sjson_create_context(0, 0, NULL);
	sjson_node* jRoot = sjson_decode(jsonCtx, data);
	bool success = false;

	if (jRoot)
	{
		const char* strEvent = sjson_get_string(jRoot, "event", NULL);
		if (!Bstrcasecmp(strEvent, "message"))
		{
			const char* strUser = sjson_get_string(jRoot, "user", NULL);
			const char* strText = sjson_get_string(jRoot, "text", NULL);

			if (cpShow) cpShow(NNB_CHATPIPE_MESSAGE, strUser ? strUser : "", strText ? strText : "");
			success = true;
		}
		else if (!Bstrcasecmp(strEvent, "join"))
		{
			const char* strUser = sjson_get_string(jRoot, "user", NULL);

			if (cpShow) cpShow(NNB_CHATPIPE_JOIN, strUser ? strUser : "", "");
			success = true;
		}
		else if (!Bstrcasecmp(strEvent, "leave"))
		{
			const char* strUser = sjson_get_string(jRoot, "user", NULL);

			if (cpShow) cpShow(NNB_CHATPIPE_LEAVE, strUser ? strUser : "", "");
			success = true;
		}

		sjson_delete_node(jsonCtx, jRoot);
	}

#ifdef DEBUGGINGAIDS
	if(success)
		LOG_F(INFO, "%s: JSON parse succeded!", __func__);
	else
		LOG_F(INFO, "%s: JSON parse failed, or unknown message!", __func__);
#endif

	sjson_destroy_context(jsonCtx);
	return success;
}

static void NNB_ChatPipe_SendMessage(const char* message)
{
	if (!pipeActive)
		return;

	sjson_context* jsonCtx = sjson_create_context(0, 0, NULL);
	sjson_node* jRoot = sjson_mkobject(jsonCtx);
	
	sjson_put_string(jsonCtx, jRoot, "event", "message");
	//sjson_put_string(jsonCtx, jRoot, "user", g_player[myconnectindex].user_name);
	OSD_StripColors(cpTempBuf, message);
	sjson_put_string(jsonCtx, jRoot, "text", cpTempBuf);
	
	char* jEncoded = sjson_stringify(jsonCtx, jRoot, NULL);
	ChatPipe_WriteToPipe(jEncoded);

	sjson_free_string(jsonCtx, jEncoded);
	sjson_delete_node(jsonCtx, jRoot);
	sjson_destroy_context(jsonCtx);
}

#ifdef _WIN32 // Windows implementation
static struct {
	HANDLE handle;
	OVERLAPPED overlapRead, overlapWrite;
	DWORD state;
	DWORD bytesRead;
	DWORD bytesToWrite;
	char readBuffer[CHATPIPE_BUFSIZE];
	char writeBuffer[CHATPIPE_BUFSIZE];
	int readFlag;
	int writeFlag;
} Pipe;

static HANDLE waitEvent;

enum chatPipeState_t
{
	PIPESTATE_CONNECTING,
	PIPESTATE_READY,
};

static bool ChatPipe_Connect(void)
{
	bool pipeConnected = ConnectNamedPipe(Pipe.handle, &Pipe.overlapRead);

	DWORD error = GetLastError();
	if (pipeConnected) // Overlapped ConnectNamedPipe should return zero
	{
		LOG_F(ERROR, "%s: Chat pipe connection failed with %ld", __func__, error);
		return false;
	}

	if (error == ERROR_IO_PENDING)
	{
		LOG_F(INFO, "%s: Chat pipe connection pending...", __func__);
		return true;
	}
	else if (error == ERROR_PIPE_CONNECTED)
	{
		//a client has already connected between creating the pipe and
		//waiting for a client to connect. This is rare but can happen.
		//When it does, the overlapped wait does not begin, so the overlapped
		//event would not be signalled. We trigger it manually so that the normal
		//workflow continues
		SetEvent(Pipe.overlapRead.hEvent);
		return false;
	}
	else
	{
		LOG_F(ERROR, "%s: Chat pipe connection failed with %ld", __func__, error);
		return false;
	}

	return false;
}

static void ChatPipe_Reconnect()
{
	// Disconnect the pipe instance. 

	if (!DisconnectNamedPipe(Pipe.handle))
	{
		LOG_F(ERROR, "%s: DisconnectNamedPipe failed with %ld.", __func__, GetLastError());
	}

	// Call a subroutine to connect to the new client. 
	Pipe.state = ChatPipe_Connect() ? PIPESTATE_CONNECTING : PIPESTATE_READY;
	Pipe.readFlag = 0;
	Pipe.writeFlag = 0;
}

static void NNB_ChatPipe_Create(const char *pipeName, nnb_chatpipe_show_t show)
{
	if (pipeActive)
	{
		LOG_F(ERROR, "%s: Already have a chat pipe!", __func__);
		return;
	}

	Bstrncpyz(cpPipeName, pipeName, sizeof(cpPipeName));
	cpShow = show;

	char fullName[96];
	snprintf(fullName, sizeof(fullName), "\\\\.\\pipe\\%s", cpPipeName);
	Pipe.handle = CreateNamedPipe(fullName,
		PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, 
		PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, 
		1, 
		CHATPIPE_BUFSIZE,
		CHATPIPE_BUFSIZE,
		CHATPIPE_TIMEOUT,
		NULL);

	if (Pipe.handle == NULL || Pipe.handle == INVALID_HANDLE_VALUE)
	{
		LOG_F(ERROR, "%s: Chat pipe creation failed", __func__);
		return;
	}

	waitEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
	Pipe.overlapRead.hEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
	Pipe.overlapWrite.hEvent = CreateEvent(NULL, FALSE, FALSE, NULL);

	Pipe.state = ChatPipe_Connect() ? PIPESTATE_CONNECTING : PIPESTATE_READY;
	Pipe.readFlag = 0;
	Pipe.writeFlag = 0;

	pipeActive = true;
}

static void ChatPipe_WriteToPipe(const char* message)
{
	if (!pipeActive)
		return;

	DWORD byteCnt;

	snprintf(Pipe.writeBuffer, sizeof(Pipe.writeBuffer), "%s", message);
	Pipe.bytesToWrite = (strlen(Pipe.writeBuffer)) * sizeof(char);

	bool success = WriteFile(
		Pipe.handle,
		Pipe.writeBuffer,
		Pipe.bytesToWrite,
		&byteCnt,
		&Pipe.overlapWrite);

	DWORD error_code = GetLastError();

	if (!success && error_code != ERROR_IO_PENDING)
	{
		LOG_F(ERROR, "%s: WriteFile failed, error code: %ld", __func__, error_code);
		ChatPipe_Reconnect(); // An error occurred; disconnect from the client. 
		return;
	}

	Pipe.writeFlag++;
}

static void ChatPipe_ReadFromPipe()
{
	bool success = ReadFile(
		Pipe.handle,
		Pipe.readBuffer,
		CHATPIPE_BUFSIZE,
		&Pipe.bytesRead,
		&Pipe.overlapRead);

	DWORD error_code = ::GetLastError();
	if (!success && error_code != ERROR_IO_PENDING)
	{
		LOG_F(ERROR, "%s: ReadFile failed, error code: %ld", __func__, error_code);
		ChatPipe_Reconnect(); // An error occurred; disconnect from the client. 
		return;
	}

	Pipe.readFlag++;

	return;
}

static void ChatPipe_OnWriteComplete()
{
	Pipe.writeFlag--;

#ifdef DEBUGGINGAIDS
	LOG_F(INFO, "%s: Write completed. (%ld bytes)", __func__, Pipe.overlapWrite.InternalHigh);
#endif
}

static void ChatPipe_OnReadComplete()
{
	Pipe.readFlag--;
	DWORD byteCnt;
	BOOL ol_result = ::GetOverlappedResult(Pipe.handle, &Pipe.overlapRead, &byteCnt, FALSE);
	if (!ol_result) {
		DWORD code = ::GetLastError();
		if (code != ERROR_MORE_DATA) {
			LOG_F(ERROR, "GetOverlappedResult failed, last error: %ld", code);
			ChatPipe_Reconnect();
			return;
		}

		LOG_F(INFO, "%s: Recieved messaged too large! (%ld > %d bytes)", __func__, byteCnt, CHATPIPE_BUFSIZE);
		ChatPipe_ReadFromPipe();
		return;
	}

	Pipe.readBuffer[byteCnt] = '\0';

	if (byteCnt > 0)
	{
		char* p = Pipe.readBuffer;

#ifdef DEBUGGINGAIDS
		LOG_F(INFO, "%s: Got messages! (%ld bytes)", __func__, byteCnt);
#endif

		for (DWORD i = 0; i < byteCnt;) // Bullshit hack because for some reason simultaneous messages get concatenated...
		{
			strcpy(cpTempBuf, p);

#ifdef DEBUGGINGAIDS
			LOG_F(INFO, "DATA: %s", cpTempBuf);
#endif

			if (!ChatPipe_ParseJSON(cpTempBuf))
				break;

			i += strlen(p) + 1;
			p += strlen(p) + 1;
		}
	}

	if(Pipe.state == PIPESTATE_CONNECTING)
	{
		LOG_F(INFO, "%s: Connection established.", __func__);
		Pipe.state = PIPESTATE_READY;
	}
	
	ChatPipe_ReadFromPipe();
}

static void NNB_ChatPipe_Poll(void) // Called once per game loop
{
	if (!pipeActive || Pipe.handle == NULL || Pipe.handle == INVALID_HANDLE_VALUE)
		return;
	
	HANDLE handles[3] = { waitEvent, Pipe.overlapRead.hEvent, Pipe.overlapWrite.hEvent };

	DWORD waitResult;

	//if (!(waitResult > 0 && waitResult != WAIT_TIMEOUT))
		//return;

	do
	{
		waitResult = WaitForMultipleObjects(3, handles, FALSE, 0);
		//LOG_F(INFO, "%s: waitResult: %ld", __func__, waitResult);
		switch (waitResult)
		{
			case WAIT_OBJECT_0:
				break;
			case WAIT_OBJECT_0 + 1:
				ChatPipe_OnReadComplete();
				break;
			case WAIT_OBJECT_0 + 2:
				ChatPipe_OnWriteComplete();
				break;
			case WAIT_TIMEOUT:
				break;
			default:
				LOG_F(ERROR, "WaitForMultipleObjects failed, error code: %ld", GetLastError());
				break;
		}
	} while (waitResult > 0 && waitResult != WAIT_TIMEOUT);
	
	return;
}
#else // Unix/Linux stuff

static void ChatPipe_WriteToPipe(const char* message)
{
	UNREFERENCED_PARAMETER(message);
}

static void NNB_ChatPipe_Create(const char *pipeName, nnb_chatpipe_show_t show)
{
	Bstrncpyz(cpPipeName, pipeName, sizeof(cpPipeName));
	cpShow = show;
	pipeActive = true;
	(void)ChatPipe_ParseJSON;   // read only from the Windows pipe
}

static void NNB_ChatPipe_Poll(void) // Called once per game loop
{
	if (!pipeActive)
		return;
}

#endif
#endif
